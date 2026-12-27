/*
 *  Plugging a device in: its place in the object tree and its bus.
 *
 *  Copyright (c) 2009 CodeSourcery
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include "hw/sysbus.h"
#include "qapi/error.h"
#include "qemu/rcu_queue.h"

static inline bool qbus_is_full(BusState *bus)
{
    BusClass *bus_class;

    if (bus->full) {
        return true;
    }
    bus_class = BUS_GET_CLASS(bus);
    return bus_class->max_dev && bus->num_children >= bus_class->max_dev;
}

/*
 * Search the tree rooted at @bus for a bus that is a subtype of
 * @bus_typename. If more than one exists, prefer one that can take another
 * device. Return the bus if found, else %NULL.
 */
static BusState *qbus_find_recursive(BusState *bus, const char *bus_typename)
{
    BusChild *kid;
    BusState *pick, *child, *ret;
    bool match = !!object_dynamic_cast(OBJECT(bus), bus_typename);

    if (match && !qbus_is_full(bus)) {
        return bus;             /* root matches and isn't full */
    }

    pick = match ? bus : NULL;

    QTAILQ_FOREACH_RCU(kid, &bus->children, sibling) {
        DeviceState *dev = kid->child;
        QLIST_FOREACH(child, &dev->child_bus, sibling) {
            ret = qbus_find_recursive(child, bus_typename);
            if (ret && !qbus_is_full(ret)) {
                return ret;     /* a descendant matches and isn't full */
            }
            if (ret && !pick) {
                pick = ret;
            }
        }
    }

    /* root or a descendant matches, but is full */
    return pick;
}

static void qdev_set_id(DeviceState *dev, const char *id)
{
    if (id) {
        object_property_add_child(machine_get_container("peripheral"), id,
                                  OBJECT(dev));
        dev->id = g_strdup(id);
    } else {
        static int anon_count;
        gchar *name = g_strdup_printf("device[%d]", anon_count++);

        object_property_add_child(machine_get_container("peripheral-anon"),
                                  name, OBJECT(dev));
        g_free(name);
    }
}

bool qdev_plug(DeviceState *dev, const char *id, Error **errp)
{
    DeviceClass *dc = DEVICE_GET_CLASS(dev);
    BusState *bus = qbus_find_recursive(sysbus_get_default(), dc->bus_type);

    if (!bus || qbus_is_full(bus)) {
        error_setg(errp, "No free '%s' bus found for device '%s'",
                   dc->bus_type, object_get_typename(OBJECT(dev)));
        object_unref(OBJECT(dev));
        return false;
    }
    qdev_set_id(dev, id);
    if (!qdev_realize(dev, bus, errp)) {
        object_unparent(OBJECT(dev));
        object_unref(OBJECT(dev));
        return false;
    }
    object_unref(OBJECT(dev));
    return true;
}
