#define DOA3_READY_DIAGNOSTIC 1
/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct {bool held;} QemuMutex;
typedef struct {struct {QemuMutex lock;
#if DOA3_READY_DIAGNOSTIC
 unsigned unlocked_work;
#endif
}pfifo;} NV2AState;
static unsigned unlocks,locks;
#if DOA3_READY_DIAGNOSTIC
static unsigned refused;
#endif
static void qemu_mutex_unlock(QemuMutex*m)
{
 assert(m->held);NV2AState*d=(NV2AState*)m;
#if DOA3_READY_DIAGNOSTIC
 assert(d->pfifo.unlocked_work); /* publication precedes actual unlock */
#endif
 m->held=false;unlocks++;
 /* Deterministic rival trylock while every ordinary GPU-idle flag is clear. */
 assert(!m->held);m->held=true;
#if DOA3_READY_DIAGNOSTIC
 assert(d->pfifo.unlocked_work);refused++;
#else
 (void)d;
#endif
 m->held=false;
}
static void qemu_mutex_lock(QemuMutex*m)
{
 assert(!m->held);m->held=true;locks++;
#if DOA3_READY_DIAGNOSTIC
 assert(((NV2AState*)m)->pfifo.unlocked_work); /* retire AFTER acquisition */
#endif
}
#include "publisher.inc"
int main(int argc,char**argv)
{
 NV2AState d={0};d.pfifo.lock.held=true;
#if DOA3_READY_DIAGNOSTIC
 if(argc>1&&argv[1][0]=='o'){d.pfifo.unlocked_work=UINT_MAX;pfifo_renderer_work_unlock(&d);return 1;}
 if(argc>1&&argv[1][0]=='u'){d.pfifo.lock.held=false;pfifo_renderer_work_lock(&d);return 1;}
#else
 (void)argc;(void)argv;
#endif
 for(unsigned i=0;i<1000;i++){
  pfifo_renderer_work_unlock(&d);
#if DOA3_READY_DIAGNOSTIC
  assert(d.pfifo.unlocked_work==1);
#endif
  pfifo_renderer_work_lock(&d);
#if DOA3_READY_DIAGNOSTIC
  assert(!d.pfifo.unlocked_work);
#endif
 }
#if DOA3_READY_DIAGNOSTIC
 assert(refused==1000);
 /* Nested guarded scopes cannot prematurely publish quiescence. */
 pfifo_renderer_work_unlock(&d);qemu_mutex_lock(&d.pfifo.lock);
 pfifo_renderer_work_unlock(&d);assert(d.pfifo.unlocked_work==2);
 pfifo_renderer_work_lock(&d);assert(d.pfifo.unlocked_work==1);
 qemu_mutex_unlock(&d.pfifo.lock);pfifo_renderer_work_lock(&d);
 assert(!d.pfifo.unlocked_work);
#endif
 assert(unlocks==locks);puts("PASS actual unlocked-owner publisher: release/acquire ordering, rival trylock, nesting");return 0;
}
