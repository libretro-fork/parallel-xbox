#ifndef SYSTEM_H
#define SYSTEM_H
/* Misc. things related to the system emulator.  */

#include "qemu/timer.h"
#include "qemu/notify.h"

/* vl.c */

/* Exit notifiers will run with BQL held. */
void qemu_add_exit_notifier(Notifier *notify);
/* Whether an exit handler runs with every other thread ended already, their
 * locks as they left them: it may neither take one nor wait for a thread. */
bool qemu_threads_gone(void);

void qemu_add_machine_init_done_notifier(Notifier *notify);
void qemu_remove_machine_init_done_notifier(Notifier *notify);

void configure_rtc(void);

void qemu_init_subsystems(void);
void qemu_init(void);

extern int autostart;

extern QEMUClockType rtc_clock;

#endif
