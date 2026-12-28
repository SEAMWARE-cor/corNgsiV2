//
// FILE            broker.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                     // bool
#include <stdio.h>                                       // snprintf
#include <stdlib.h>                                      // abort
#include <string.h>                                      // memset, strcmp, strlen

#include "corAlloc/CorAlloc.h"                           // CorAlloc
#include "corAlloc/corAllocBufferInit.h"                 // corAllocBufferInit
#include "corAlloc/corAlloc.h"                           // corAlloc
#include "corAlloc/corAllocStrdup.h"                     // corAllocStrdup
#include "corJson/CorJson.h"                             // CorJson
#include "corJson/corJsonCreate.h"                       // corJsonCreate
#include "corJson/corJsonParse.h"                        // corJsonParse
#include "corJson/corJsonRender.h"                       // corJsonFastRender
#include "corJson/corJsonRenderSize.h"                   // corJsonFastRenderSize
#include "corJsonld/corLdInit.h"                         // corLdInit, corLdCoreContext
#include "corNgsild/corNgsild.h"                         // corNgsild
#include "corNgsild/ldCoreTermIds.h"                     // ldCoreTermIdsInit
#include "corNgsild/ldExtensionTerms.h"                  // ldExtensionTermsAdd, ldTemporalTermsAdd
#include "corNgsild/ldInit.h"                            // ldInit
#include "corRest/corRest.h"                             // corRest
#include "corRest/corRestStateInit.h"                    // corRestStateInit, corRestStateRelease

#include "serviceRoutines/deleteEntity.h"                // deleteEntity
#include "serviceRoutines/deleteEntityAttr.h"            // deleteEntityAttr
#include "serviceRoutines/deleteSubscription.h"          // deleteSubscription
#include "serviceRoutines/entityTypeSelected.h"          // entityTypeSelected
#include "serviceRoutines/getEntities.h"                 // getEntities
#include "serviceRoutines/getEntity.h"                   // getEntity
#include "serviceRoutines/getSubscription.h"             // getSubscription
#include "serviceRoutines/getSubscriptions.h"            // getSubscriptions
#include "serviceRoutines/getTypes.h"                    // getTypes
#include "serviceRoutines/patchSubscription.h"           // patchSubscription
#include "serviceRoutines/postEntities.h"                // postEntities
#include "serviceRoutines/postEntityAttrs.h"             // postEntityAttrs
#include "serviceRoutines/postEntityBatchUpdate.h"       // postEntityBatchUpdate
#include "serviceRoutines/postEntityBatchUpsert.h"       // postEntityBatchUpsert
#include "serviceRoutines/postSubscriptions.h"           // postSubscriptions
#include "serviceRoutines/replaceEntity.h"               // replaceEntity
#include "db/Tenant.h"                                   // Tenant, tenantLookup, tenantGetOrCreate, tenantNameValid

#include "broker.h"                                      // Own interface



// -----------------------------------------------------------------------------
//
// The service routines, and what they do
//
void (*brokerRoutine)(const char* name) = NULL;

static bool routine(const char* name)
{
  if (brokerRoutine != NULL)
    brokerRoutine(name);
  return true;
}

#define ROUTINE(name)  bool name(void) { return routine(#name); }

ROUTINE(deleteEntity)
ROUTINE(deleteEntityAttr)
ROUTINE(deleteSubscription)
ROUTINE(getEntities)
ROUTINE(getEntity)
ROUTINE(getSubscription)
ROUTINE(getSubscriptions)
ROUTINE(getTypes)
ROUTINE(patchSubscription)
ROUTINE(postEntities)
ROUTINE(postEntityAttrs)
ROUTINE(postEntityBatchUpdate)
ROUTINE(postEntityBatchUpsert)
ROUTINE(postSubscriptions)
ROUTINE(replaceEntity)

bool entityTypeSelected(CorNode* entityP)
{
  return (entityP != NULL);
}



// -----------------------------------------------------------------------------
//
// The tenants: any name with no space in it; one, that is set up when it is first created
//
bool          brokerTenants = true;
static Tenant tenant;

bool tenantNameValid(const char* name, char* why, int whySize)
{
  if (strchr(name, ' ') == NULL)
    return true;

  snprintf(why, whySize, "a space");
  return false;
}

Tenant* tenantLookup(const char* name)
{
  return (strcmp(tenant.name, name) == 0) ? &tenant : NULL;
}

Tenant* tenantGetOrCreate(const char* name)
{
  if (brokerTenants == false)
    return NULL;

  snprintf(tenant.name, sizeof(tenant.name), "%s", name);
  return &tenant;
}



// -----------------------------------------------------------------------------
//
// The core @context, once per process
//
static char* noDownload(const char* url, int* statusCodeP)
{
  *statusCodeP = 404;
  return NULL;
}

static void contextError(int status, const char* title, const char* detail)
{
  fprintf(stderr, "@context: %d %s: %s\n", status, title, (detail != NULL) ? detail : "");
}

static void coreContext(void)
{
  static CorAlloc contextAlloc;
  static bool     done = false;

  if (done == true)
    return;

  done = true;
  corAllocBufferInit(&contextAlloc, NULL, 0, 256 * 1024, NULL, "contexts");

  if ((corLdInit(&contextAlloc, NULL, noDownload, contextError) != 0) || (ldExtensionTermsAdd(&contextAlloc) != 0) ||
      (ldTemporalTermsAdd(&contextAlloc) != 0) || (ldCoreTermIdsInit(&contextAlloc) != 0) || (ldInit() != 0))
    abort();
}



// -----------------------------------------------------------------------------
//
// brokerRequest -
//
void brokerRequest(const char* json)
{
  static bool first = true;

  if (first == false)
    corRestStateRelease();
  first = false;

  coreContext();
  corRestStateInit(NULL, "/", "GET");
  memset(&corNgsild, 0, sizeof(corNgsild));

  corNgsild.limit        = 20;                             // as ldPreDispatchHook has it
  corNgsild.contextP     = corLdCoreContext();
  corRest.in.requestTree = (json != NULL) ? brokerTree(json) : NULL;
}



// -----------------------------------------------------------------------------
//
// brokerHeader -
//
void brokerHeader(const char* name, const char* value)
{
  int              n    = corRest.in.httpHeaderCount;
  CorRestKeyValue* newV = (CorRestKeyValue*) corAlloc(corRest.kallocP, (n + 1) * sizeof(CorRestKeyValue));

  for (int ix = 0; ix < n; ix++)
    newV[ix] = corRest.in.httpHeaderV[ix];

  newV[n].key   = (char*) name;
  newV[n].value = (char*) value;

  corRest.in.httpHeaderV     = newV;
  corRest.in.httpHeaderCount = n + 1;
}



// -----------------------------------------------------------------------------
//
// brokerTree -
//
CorNode* brokerTree(const char* json)
{
  CorJson corJson;

  return corJsonParse(corJsonCreate(&corJson, corRest.kallocP), corAllocStrdup(corRest.kallocP, json));
}



// -----------------------------------------------------------------------------
//
// brokerJson -
//
const char* brokerJson(CorNode* treeP)
{
  if (treeP == NULL)
    return "null";

  char* json = corAlloc(corRest.kallocP, corJsonFastRenderSize(treeP) + 1);

  corJsonFastRender(treeP, json);
  return json;
}
