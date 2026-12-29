#ifndef V2_HEADERS_H_
#define V2_HEADERS_H_

//
// FILE            v2Headers.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool

#include "corTree/CorNode.h"                            // CorNode



// -----------------------------------------------------------------------------
//
// v2HeaderValue - the value of a request header, NULL if the request has none
//
extern const char* v2HeaderValue(const char* name);



// -----------------------------------------------------------------------------
//
// v2TenantSet - Fiware-Service: the request's tenant (NGSI-LD's NGSILD-Tenant)
//
// false: the request is answered - an error, or, for a tenant that does not exist, what NGSIv2 answers for a
// service with no entities: an empty array (query), 404 (retrieve).
//
extern bool v2TenantSet(bool retrieve);



// -----------------------------------------------------------------------------
//
// v2TenantCreateSet - Fiware-Service for a creation: a tenant that does not exist is created. false: the 400/500 is set
//
extern bool v2TenantCreateSet(void);



// -----------------------------------------------------------------------------
//
// v2ScopeCreateSet - Fiware-ServicePath for a creation: the entity's Scope, none for "/". false: the 400 is set
//
extern bool v2ScopeCreateSet(CorNode* entityP);



// -----------------------------------------------------------------------------
//
// v2ScopeSet - Fiware-ServicePath: the request's scope selection, NGSI-LD's scopeQ (its grammar, § 7.2.5)
//
// retrieve: one entity is read (by id) - Fiware-ServicePath "/" is then checked on the entity (v2ScopeCheck); else a
// query, "/" its entities with no Scope.
//
// false: not a scope query - the 400 is set.
//
extern bool v2ScopeSet(bool retrieve);



// -----------------------------------------------------------------------------
//
// v2ScopeMatch - the entity entityP (storage form) within the Fiware-ServicePath (v2ScopeSet)
//
extern bool v2ScopeMatch(CorNode* entityP);



// -----------------------------------------------------------------------------
//
// v2ScopeIn - the entity entityP (storage form) against the Fiware-ServicePath; false: out of it - the 404 is set
//
extern bool v2ScopeIn(CorNode* entityP);



// -----------------------------------------------------------------------------
//
// v2ScopeCheck - the retrieved entity (storage form) against the Fiware-ServicePath: 404 when it is out of it
//
// NGSI-LD's Retrieve Entity has no scopeQ; NGSIv2's retrieve is within its service path.
//
extern void v2ScopeCheck(void);



// -----------------------------------------------------------------------------
//
// v2CountHeader - options=count: the response header Fiware-Total-Count, with n
//
extern void v2CountHeader(int n);

#endif  // V2_HEADERS_H_
