#ifndef V2_NOTIFY_H_
#define V2_NOTIFY_H_

//
// FILE            v2Notify.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include "corAlloc/CorAlloc.h"                          // CorAlloc
#include "corTree/CorNode.h"                            // CorNode
#include "corNgsild/LdSubCache.h"                       // LdSubCacheItem
#include "corNgsild/ldNotifyV2.h"                       // LdNotifyBody



// -----------------------------------------------------------------------------
//
// v2NotifyRender - a notification in one of NGSIv2's formats (corNgsild's LdNotifyV2Hook)
//
extern int v2NotifyRender(LdSubCacheItem* itemP, CorNode* dataP, const char* tenant, LdNotifyBody** bodyVP, CorAlloc* allocP);




// -----------------------------------------------------------------------------
//
// v2NotifyCustomCheck - an x-ngsiv2-httpCustom as sent: NULL when right, else what is wrong (corNgsild's LdNotifyV2CustomCheck)
//
extern const char* v2NotifyCustomCheck(CorNode* httpCustomP);

// -----------------------------------------------------------------------------
//
// v2SubIdOf - an NGSI-LD subscription id as NGSIv2's: without its "urn:ngsi-ld:Subscription:" (else whole)
//
extern const char* v2SubIdOf(const char* subId);



// -----------------------------------------------------------------------------
//
// v2JexlMatch - a subscription's jexlExpression (x-ngsiv2-jexlExpression) true for the entity entityP (as stored), in
//               the tenant tenant - the broker's ldSubV2JexlMatch
//
extern bool v2JexlMatch(LdSubCacheItem* itemP, CorNode* entityP, const char* tenant);



#endif  // V2_NOTIFY_H_
