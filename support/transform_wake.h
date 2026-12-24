/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef H700_TRANSFORM_WAKE_H
#define H700_TRANSFORM_WAKE_H

/*
 * Single transform worker experiment. Call after publishing a valid task.
 * pending is the number of earlier tasks returned by the queue increment.
 * The caller still signals on a result request, a flush or shutdown.
 */
static inline int h700_wake_transform(unsigned pending, unsigned vertices)
{
    return pending >= 3 || vertices > 512;
}

#endif
