/*
 * QEMU aio implementation
 *
 * Copyright IBM Corp., 2008
 * Copyright Red Hat Inc., 2012
 *
 * Authors:
 *  Anthony Liguori   <aliguori@us.ibm.com>
 *  Paolo Bonzini     <pbonzini@redhat.com>
 *
 * This work is licensed under the terms of the GNU GPL, version 2.  See
 * the COPYING file in the top-level directory.
 *
 * Contributions after 2012-01-13 are licensed under the terms of the
 * GNU GPL, version 2 or (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "block/block.h"
#include "qemu/main-loop.h"
#include "qemu/queue.h"
#include "qemu/sockets.h"
#include "qapi/error.h"
#include "qemu/rcu_queue.h"
#include "qemu/error-report.h"

struct AioHandler {
    EventNotifier *e;
    IOHandler *io_read;
    IOHandler *io_write;
    EventNotifierHandler *io_notify;
    GPollFD pfd;
    int deleted;
    void *opaque;
    QLIST_RCU_ENTRY(AioHandler) node;
};

static void aio_remove_fd_handler(AioContext *ctx, AioHandler *node)
{
    /*
     * If the GSource is in the process of being destroyed then
     * g_source_remove_poll() causes an assertion failure.  Skip
     * removal in that case, because glib cleans up its state during
     * destruction anyway.
     */
    if (!g_source_is_destroyed(&ctx->source)) {
        g_source_remove_poll(&ctx->source, &node->pfd);
    }

    /* If aio_poll is in progress, just mark the node as deleted */
    if (ctx->handler_walk_depth) {
        node->deleted = 1;
        node->pfd.revents = 0;
    } else {
        /* Otherwise, delete it for real.  We can't just mark it as
         * deleted because deleted nodes are only cleaned up after
         * leaving the outer handler walk.
         */
        QLIST_SAFE_REMOVE_RCU(node, node);
        g_free(node);
    }
}

/* Keep the external-handle setup off the normal CRT-descriptor path; inlining
 * its error handling increases register spills in aio_set_fd_handler. */
static __attribute__((noinline)) bool aio_select_raw_socket(AioContext *ctx,
                                                           int fd,
                                                           IOHandler *io_read,
                                                           IOHandler *io_write)
{
    long bitmask = 0;
    if (io_read) {
        bitmask |= FD_READ | FD_ACCEPT | FD_CLOSE;
    }
    if (io_write) {
        bitmask |= FD_WRITE | FD_CONNECT;
    }
    /* WSAEventSelect also makes the socket nonblocking. Validate before
     * publishing a node or replacing an old handler. */
    if (WSAEventSelect((SOCKET)(uintptr_t)(unsigned int)fd,
                       event_notifier_get_handle(&ctx->notifier), bitmask)) {
        error_report("WSAEventSelect failed for socket=%d: %d", fd,
                     WSAGetLastError());
        return false;
    }
    return true;
}

void aio_set_fd_handler(AioContext *ctx,
                        int fd,
                        IOHandler *io_read,
                        IOHandler *io_write,
                        AioPollFn *io_poll,
                        IOHandler *io_poll_ready,
                        void *opaque)
{
    AioHandler *old_node;
    AioHandler *node = NULL;
    SOCKET s;
    bool is_socket = fd_is_socket(fd);

    aio_assert_handler_owner(ctx);
    s = is_socket ? (SOCKET)_get_osfhandle(fd) :
                    (SOCKET)(uintptr_t)(unsigned int)fd;
    /* External backends can pass a raw Winsock handle rather than a QEMU
     * CRT descriptor. */
    if (!is_socket && (io_read || io_write) &&
        !aio_select_raw_socket(ctx, fd, io_read, io_write)) {
        return;
    }

    aio_assert_handler_owner(ctx);
    QLIST_FOREACH_RCU(old_node, &ctx->aio_handlers, node) {
        if (old_node->pfd.fd == s && !old_node->deleted) {
            break;
        }
    }

    if (io_read || io_write) {
        /* Alloc and insert if it's not already there */
        node = g_new0(AioHandler, 1);
        node->pfd.fd = s;

        node->pfd.events = 0;
        if (io_read) {
            node->pfd.events |= G_IO_IN;
        }
        if (io_write) {
            node->pfd.events |= G_IO_OUT;
        }

        node->e = &ctx->notifier;

        /* Update handler with latest information */
        node->opaque = opaque;
        node->io_read = io_read;
        node->io_write = io_write;

        QLIST_INSERT_HEAD_RCU(&ctx->aio_handlers, node, node);
        if (is_socket) {
            HANDLE event = event_notifier_get_handle(&ctx->notifier);
            long bitmask = 0;
            if (io_read) {
                bitmask |= FD_READ | FD_ACCEPT | FD_CLOSE;
            }
            if (io_write) {
                bitmask |= FD_WRITE | FD_CONNECT;
            }
            qemu_socket_select_nofail(fd, event, bitmask);
        }
    }
    if (old_node) {
        aio_remove_fd_handler(ctx, old_node);
    }

    aio_notify(ctx);
}

void aio_set_event_notifier(AioContext *ctx,
                            EventNotifier *e,
                            EventNotifierHandler *io_notify,
                            AioPollFn *io_poll,
                            EventNotifierHandler *io_poll_ready)
{
    AioHandler *node;

    aio_assert_handler_owner(ctx);
    QLIST_FOREACH_RCU(node, &ctx->aio_handlers, node) {
        if (node->e == e && !node->deleted) {
            break;
        }
    }

    /* Are we deleting the fd handler? */
    if (!io_notify) {
        if (node) {
            aio_remove_fd_handler(ctx, node);
        }
    } else {
        if (node == NULL) {
            /* Alloc and insert if it's not already there */
            node = g_new0(AioHandler, 1);
            node->e = e;
            node->pfd.fd = (uintptr_t)event_notifier_get_handle(e);
            node->pfd.events = G_IO_IN;
            QLIST_INSERT_HEAD_RCU(&ctx->aio_handlers, node, node);

            g_source_add_poll(&ctx->source, &node->pfd);
        }
        /* Update handler with latest information */
        node->io_notify = io_notify;
    }

    aio_notify(ctx);
}

bool aio_prepare(AioContext *ctx)
{
    static struct timeval tv0;
    AioHandler *node;
    bool have_select_revents = false;
    fd_set rfds, wfds;

    /*
     * We have to walk very carefully in case aio_set_fd_handler is
     * called while we're walking.
     */
    aio_handler_walk_begin(ctx);

    /* fill fd sets */
    FD_ZERO(&rfds);
    FD_ZERO(&wfds);
    QLIST_FOREACH_RCU(node, &ctx->aio_handlers, node) {
        if (node->io_read) {
            FD_SET ((SOCKET)node->pfd.fd, &rfds);
        }
        if (node->io_write) {
            FD_SET ((SOCKET)node->pfd.fd, &wfds);
        }
    }

    if (select(0, &rfds, &wfds, NULL, &tv0) > 0) {
        QLIST_FOREACH_RCU(node, &ctx->aio_handlers, node) {
            node->pfd.revents = 0;
            if (FD_ISSET(node->pfd.fd, &rfds)) {
                node->pfd.revents |= G_IO_IN;
                have_select_revents = true;
            }

            if (FD_ISSET(node->pfd.fd, &wfds)) {
                node->pfd.revents |= G_IO_OUT;
                have_select_revents = true;
            }
        }
    }

    aio_handler_walk_end(ctx);
    return have_select_revents;
}

bool aio_pending(AioContext *ctx)
{
    AioHandler *node;
    bool result = false;

    /*
     * We have to walk very carefully in case aio_set_fd_handler is
     * called while we're walking.
     */
    aio_handler_walk_begin(ctx);
    QLIST_FOREACH_RCU(node, &ctx->aio_handlers, node) {
        if (node->pfd.revents && node->io_notify) {
            result = true;
            break;
        }

        if ((node->pfd.revents & G_IO_IN) && node->io_read) {
            result = true;
            break;
        }
        if ((node->pfd.revents & G_IO_OUT) && node->io_write) {
            result = true;
            break;
        }
    }

    aio_handler_walk_end(ctx);
    return result;
}

static bool aio_dispatch_handlers(AioContext *ctx, HANDLE event)
{
    AioHandler *node;
    bool progress = false;
    AioHandler *tmp;

    /*
     * We have to walk very carefully in case aio_set_fd_handler is
     * called while we're walking.
     */
    QLIST_FOREACH_SAFE_RCU(node, &ctx->aio_handlers, node, tmp) {
        int revents = node->pfd.revents;

        if (!node->deleted &&
            (revents || event_notifier_get_handle(node->e) == event) &&
            node->io_notify) {
            node->pfd.revents = 0;
            node->io_notify(node->e);

            /* aio_notify() does not count as progress */
            if (node->e != &ctx->notifier) {
                progress = true;
            }
        }

        if (!node->deleted &&
            (node->io_read || node->io_write)) {
            node->pfd.revents = 0;
            if ((revents & G_IO_IN) && node->io_read) {
                node->io_read(node->opaque);
                progress = true;
            }
            if ((revents & G_IO_OUT) && node->io_write) {
                node->io_write(node->opaque);
                progress = true;
            }

            /* if the next select() will return an event, we have progressed */
            if (event == event_notifier_get_handle(&ctx->notifier)) {
                WSANETWORKEVENTS ev;
                WSAEnumNetworkEvents(node->pfd.fd, event, &ev);
                if (ev.lNetworkEvents) {
                    progress = true;
                }
            }
        }

        if (node->deleted) {
            if (aio_handlers_can_reclaim(ctx)) {
                QLIST_SAFE_REMOVE_RCU(node, node);
                g_free(node);
            }
        }
    }

    return progress;
}

void aio_dispatch(AioContext *ctx)
{
    aio_handler_walk_begin(ctx);
    aio_bh_poll(ctx);
    aio_dispatch_handlers(ctx, INVALID_HANDLE_VALUE);
    aio_handler_walk_end(ctx);
}

bool aio_context_setup(AioContext *ctx, Error **errp)
{
    return true;
}

void aio_context_destroy(AioContext *ctx)
{
}

void aio_context_set_aio_params(AioContext *ctx, int64_t max_batch)
{
}

/* Whether anything but the context's own notifier waits on a handle or
 * socket: the libretro main loop (main-loop.c) polls only then */
bool aio_has_fd_handlers(AioContext *ctx)
{
    AioHandler *node;

    aio_assert_handler_owner(ctx);
    QLIST_FOREACH_RCU(node, &ctx->aio_handlers, node) {
        if (!node->deleted && node->e != &ctx->notifier) {
            return true;
        }
    }
    return false;
}
