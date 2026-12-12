#ifndef SRC_V2_SUBSCRIPTIONS_H_
#define SRC_V2_SUBSCRIPTIONS_H_

//
// FILE            v2Subscriptions.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                     // bool



// -----------------------------------------------------------------------------
//
// The /v2/subscriptions routes
//
extern bool v2GetSubscriptions(void);
extern bool v2GetSubscription(void);
extern bool v2PostSubscriptions(void);
extern bool v2PatchSubscription(void);
extern bool v2DeleteSubscription(void);

#endif  // SRC_V2_SUBSCRIPTIONS_H_
