//
// FILE            v2EntitiesWrite.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <string.h>                                     // strcmp, strlen, memcpy

#include "corAlloc/corAllocLib.h"                       // corAlloc
#include "corTree/CorNode.h"                            // CorNode
#include "corTree/corTreeBuilder.h"                     // corTreeChildRemove
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corTree/corTreeClone.h"                       // corTreeClone
#include "corJsonld/corLdExpandTree.h"                  // corLdExpandTree
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild
#include "corNgsild/LdFormat.h"                         // LdFormatNormalized
#include "corNgsild/LdProblem.h"                        // LD_ERROR_*

#include "serviceRoutines/postEntities.h"               // postEntities
#include "serviceRoutines/postEntityAttrs.h"            // postEntityAttrs
#include "serviceRoutines/getEntity.h"                  // getEntity
#include "serviceRoutines/deleteEntity.h"               // deleteEntity

#include "v2EntityToLd.h"                               // v2EntityToLd
#include "v2Headers.h"                                  // v2TenantSet, v2TenantCreateSet, v2ScopeSet, v2ScopeCheck, v2ScopeCreateSet, v2HeaderValue
#include "v2Q.h"                                        // v2FeaturesCheck
#include "v2Options.h"                                  // v2OptionIs
#include "v2EntitiesWrite.h"                            // Own interface



// -----------------------------------------------------------------------------
//
// outReset - forget the answer an NGSI-LD routine gave, for the next routine of the same request to give its own
//
static void outReset(int headerCount)
{
  corRest.out.httpStatusCode   = 200;
  corRest.out.problemType      = NULL;
  corRest.out.problemTitle     = NULL;
  corRest.out.problemExtras    = NULL;
  corRest.out.problemDetail[0] = 0;
  corRest.out.responseTree     = NULL;
  corRest.out.headerCount      = headerCount;
}



// -----------------------------------------------------------------------------
//
// locationSet - NGSIv2's Location of a created entity: /v2/entities/{id}?type={type}, for NGSI-LD's
//
static void locationSet(const char* entityId, const char* entityType)
{
  for (int ix = 0; ix < corRest.out.headerCount; ix++)
  {
    if (strcmp(corRest.out.headerV[ix].key, "Location") != 0)
      continue;

    int   idLen   = strlen(entityId);
    int   typeLen = strlen(entityType);
    char* out     = corAlloc(corRest.kallocP, sizeof("/v2/entities/?type=") + idLen + typeLen);
    int   oIx     = 0;

    memcpy(out, "/v2/entities/", sizeof("/v2/entities/") - 1);  oIx += sizeof("/v2/entities/") - 1;
    memcpy(&out[oIx], entityId, idLen);                          oIx += idLen;
    memcpy(&out[oIx], "?type=", sizeof("?type=") - 1);           oIx += sizeof("?type=") - 1;
    memcpy(&out[oIx], entityType, typeLen + 1);

    corRest.out.headerV[ix].value = out;
    return;
  }
}



// -----------------------------------------------------------------------------
//
// v2PostEntities - POST /v2/entities
//
// The NGSIv2 entity is made the NGSI-LD entity it is stored as (v2EntityToLd), expanded with the broker's default
// user @context - what an NGSI-LD request with no Link header is expanded with - and created by NGSI-LD's Create
// Entity. 201 and Location /v2/entities/{id}?type={type}; an entity that exists is a 422 (NGSI-LD's 409), unless
// options=upsert: then its attributes are appended, by NGSI-LD's Append Entity Attributes, as NGSIv2's upsert does,
// and the answer is 204.
//
bool v2PostEntities(void)
{
  if ((v2FeaturesCheck() == false) || (v2TenantCreateSet() == false))
    return true;

  CorNode* entityP = corRest.in.requestTree;

  if (v2EntityToLd(entityP, v2OptionIs("keyValues"), corRest.kallocP) == false)
    return true;

  if (v2ScopeCreateSet(entityP) == false)
    return true;

  const char* entityId   = corTreeLookup(entityP, "id")->value.s;      // both there, strings: v2EntityToLd
  const char* entityType = corTreeLookup(entityP, "type")->value.s;
  bool        upsert     = v2OptionIs("upsert");

  corNgsild.format   = LdFormatNormalized;                               // keyValues was NGSIv2's: the body is normalized now
  corNgsild.contextP = corLdExpandTree(entityP, corNgsild.contextP, corRest.kallocP);

  CorNode* appendP      = (upsert == true) ? corTreeClone(corRest.kallocP, entityP) : NULL;   // the create may alter its tree
  int      headerCount  = corRest.out.headerCount;

  postEntities();

  if (corRest.out.httpStatusCode == 201)
  {
    locationSet(entityId, entityType);
    return true;
  }

  if ((corRest.out.problemType == NULL) || (strcmp(corRest.out.problemType, LD_ERROR_ALREADY_EXISTS) != 0))
    return true;

  if (upsert == false)
  {
    ldError(422, LD_ERROR_ALREADY_EXISTS, "Already Exists", "Already Exists");
    return true;
  }

  //
  // upsert, and the entity exists: its attributes appended - not its id, not its type (an NGSI-LD append adds a type)
  //
  corTreeChildRemove(appendP, corTreeLookup(appendP, "id"));
  corTreeChildRemove(appendP, corTreeLookup(appendP, "type"));

  outReset(headerCount);
  corRest.in.requestTree = appendP;
  corRest.in.wildcard[0] = (char*) entityId;

  postEntityAttrs();

  return true;
}



// -----------------------------------------------------------------------------
//
// v2DeleteEntity - DELETE /v2/entities/{id}
//
// NGSI-LD's Delete Entity, ?type selecting as in NGSI-LD. With a Fiware-ServicePath (but "/#", every path), the entity
// must be in it, as a retrieve's must: else 404. That takes a retrieve first - only then.
//
bool v2DeleteEntity(void)
{
  if ((v2FeaturesCheck() == false) || (v2TenantSet(true) == false))
    return true;

  const char* servicePath = v2HeaderValue("Fiware-ServicePath");

  if ((servicePath != NULL) && (servicePath[0] != 0) && (strcmp(servicePath, "/#") != 0))
  {
    int headerCount = corRest.out.headerCount;

    if (v2ScopeSet() == false)
      return true;

    getEntity();
    v2ScopeCheck();

    if (corRest.out.problemType != NULL)
      return true;

    outReset(headerCount);
  }

  deleteEntity();

  return true;
}
