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

#endif  // V2_NOTIFY_H_
