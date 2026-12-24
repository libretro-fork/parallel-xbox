/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef PGRAPH_D3D_SPV_PRINTF_H
#define PGRAPH_D3D_SPV_PRINTF_H

/* A function whose argument fmt is a format, with its values from args on:
 * the compiler checks them */
#if defined(__clang__)
#define SPV_PRINTF(fmt, args) __attribute__((format(printf, fmt, args)))
#elif defined(__GNUC__)
#define SPV_PRINTF(fmt, args) __attribute__((format(gnu_printf, fmt, args)))
#else
#define SPV_PRINTF(fmt, args)
#endif

#endif
