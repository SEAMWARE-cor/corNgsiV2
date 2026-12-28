#ifndef TEST_UNIT_BROKER_H_
#define TEST_UNIT_BROKER_H_

//
// FILE            broker.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The broker around the plugin, in the unit tests: a request, its answer, and coraine's service routines, which do what a
// test has them do.
//
#include <stdbool.h>                                     // bool

#include "corTree/CorNode.h"                             // CorNode



// -----------------------------------------------------------------------------
//
// brokerRoutine - what every service routine does (getEntities, postEntities, ...), given its name; NULL: nothing - no error, no
//                 response. It sets corRest.out as the routine would
//
extern void (*brokerRoutine)(const char* name);



// -----------------------------------------------------------------------------
//
// brokerTenants - false: a tenant cannot be set up (tenantGetOrCreate gives NULL)
//
extern bool brokerTenants;



// -----------------------------------------------------------------------------
//
// brokerRequest - a new request: the thread's CorRestState, with NGSI-LD's core @context, and the tree of the body json (NULL: none). The memory
//                 of the request before is freed, brokerJson's strings too
//
extern void brokerRequest(const char* json);



// -----------------------------------------------------------------------------
//
// brokerHeader - a header of the request
//
extern void brokerHeader(const char* name, const char* value);



// -----------------------------------------------------------------------------
//
// brokerTree, brokerJson - a JSON text as a tree in the request's memory; a tree as JSON text ("null" for NULL)
//
extern CorNode*    brokerTree(const char* json);
extern const char* brokerJson(CorNode* treeP);

#endif  // TEST_UNIT_BROKER_H_
