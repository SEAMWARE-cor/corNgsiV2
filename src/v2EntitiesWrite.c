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
#include <stdlib.h>                                     // qsort
#include <string.h>                                     // strcmp, strlen, memcpy, strcasecmp

#include "corAlloc/corAllocLib.h"                       // corAlloc
#include "corTree/CorNode.h"                            // CorNode
#include "corTree/corTreeBuilder.h"                     // corTreeChildRemove
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corTree/corTreeClone.h"                       // corTreeClone
#include "corJsonld/corLdExpandTree.h"                  // corLdExpandTree
#include "corJsonld/corLdCompact.h"                     // corLdCompact
#include "corJsonld/corLdInit.h"                        // corLdCoreContext
#include "corJsonld/corLdExpand.h"                      // corLdExpand
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild
#include "corNgsild/LdFormat.h"                         // LdFormatNormalized
#include "corNgsild/LdProblem.h"                        // LD_ERROR_*
#include "corNgsild/ldError.h"                          // ldError
#include "corNgsild/ldEntityToApi.h"                    // ldEntityToApiTimesKept
#include "corNgsild/ldTermId.h"                         // ldTermId, ldNodeRename
#include "corNgsild/CorTerm.h"                          // CorTermType, CorTermScope, ...
#include "corNgsild/ldRegCache.h"                       // ldRegCacheItemsTotal
#include "corNgsild/ldCheckDateTime.h"                  // ldIsoToNanoseconds
#include "corNgsild/ldCheckEntity.h"                    // ldCheckEntity

#include "serviceRoutines/postEntities.h"               // postEntities
#include "serviceRoutines/postEntityAttrs.h"            // postEntityAttrs
#include "serviceRoutines/getEntity.h"                  // getEntity
#include "serviceRoutines/deleteEntity.h"               // deleteEntity
#include "serviceRoutines/deleteEntityAttr.h"           // deleteEntityAttr
#include "serviceRoutines/replaceEntity.h"              // replaceEntity
#include "serviceRoutines/postEntityBatchUpdate.h"      // postEntityBatchUpdate
#include "serviceRoutines/postEntityBatchUpsert.h"      // postEntityBatchUpsert
#include "serviceRoutines/entityTypeSelected.h"         // entityTypeSelected

#include "v2EntityToLd.h"                               // v2EntityToLd, v2AttrsToLd, v2AttrToLd
#include "v2EntityFromLd.h"                             // v2EntityFromLd, v2LdValueKeyIs
#include "v2Builtins.h"                                 // V2Projection, v2ProjectionGet
#include "v2Headers.h"                                  // v2TenantSet, v2TenantCreateSet, v2ScopeSet, v2ScopeCheck, v2ScopeIn, v2ScopeCreateSet, v2HeaderValue
#include "v2Q.h"                                        // v2FeaturesCheck
#include "v2Geo.h"                                      // v2NumberParse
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
// entityDeleteRun - NGSI-LD's Delete Entity of {id} (wildcard 0), the type selecting as in NGSI-LD. With a
//                   Fiware-ServicePath (but "/#", every path), the entity must be in it, as a retrieve's must: else
//                   404. That takes a retrieve first - only then.
//
static void entityDeleteRun(void)
{
  const char* servicePath = v2HeaderValue("Fiware-ServicePath");

  if ((servicePath != NULL) && (servicePath[0] != 0) && (strcmp(servicePath, "/#") != 0))
  {
    int headerCount = corRest.out.headerCount;

    if (v2ScopeSet(corRest.in.wildcard[0] != NULL) == false)
      return;

    getEntity();
    v2ScopeCheck();

    if (corRest.out.problemType != NULL)
      return;

    outReset(headerCount);
  }

  deleteEntity();
}



// -----------------------------------------------------------------------------
//
// v2DeleteEntity - DELETE /v2/entities/{id}
//
bool v2DeleteEntity(void)
{
  if ((v2FeaturesCheck() == false) || (v2TenantSet(true) == false))
    return true;

  entityDeleteRun();

  return true;
}



// -----------------------------------------------------------------------------
//
// entityRetrieve - the entity {entityId} an update is about, NGSI-LD API form, names expanded; NULL after the error
//
// attrsV: the attributes it is projected on (NULL: all). Fiware-ServicePath selects as in a retrieve: an entity outside
// the path is a 404. The answer of the retrieve is forgotten: the update gives its own.
//
static CorNode* entityRetrieve(char** attrsV)
{
  int headerCount = corRest.out.headerCount;

  if (v2ScopeSet(corRest.in.wildcard[0] != NULL) == false)
    return NULL;

  corNgsild.attrsV = attrsV;
  getEntity();
  v2ScopeCheck();
  corNgsild.attrsV = NULL;

  if ((corRest.out.problemType != NULL) || (corRest.out.responseTree == NULL))
    return NULL;

  CorNode* entityP = corRest.out.responseTree;

  ldEntityToApiTimesKept(entityP, &corRest.kalloc);
  outReset(headerCount);

  return entityP;
}



// -----------------------------------------------------------------------------
//
// attrNamesOf - the names of the attributes of an update (expanded), for entityRetrieve to project on
//
static char** attrNamesOf(CorNode* attrsP)
{
  int n = 0;

  for (CorNode* attrP = attrsP->value.head; attrP != NULL; attrP = attrP->next)
    n++;

  char** namesV = (char**) corAlloc(corRest.kallocP, (n + 1) * sizeof(char*));

  n = 0;
  for (CorNode* attrP = attrsP->value.head; attrP != NULL; attrP = attrP->next)
    namesV[n++] = attrP->name;

  namesV[n] = NULL;

  return namesV;
}



// -----------------------------------------------------------------------------
//
// sysTimesToStore - a kept sub-attribute's createdAt and modifiedAt, once each, as the store keeps them (epoch
//                   nanoseconds). The entity they come from was read with its times kept (ldEntityToApiTimesKept):
//                   the write keeps them as they are (ISO text was up to 999 ns off - no longer the entity's createdAt,
//                   so stored beside it). A sub-attribute stored before with repeated pairs - a time as ISO text, the
//                   write's beside it, one more per update - keeps its first one, its own, made a time: the rest is
//                   dropped.
//
static void sysTimesToStore(CorNode* subAttrP)
{
  bool     createdSeen  = false;
  bool     modifiedSeen = false;
  CorNode* mP           = subAttrP->value.head;

  while (mP != NULL)
  {
    CorNode*    nextP = mP->next;
    const char* name  = (mP->name != NULL) ? mP->name : "";
    bool*       seenP = (strcmp(name, "createdAt") == 0) ? &createdSeen : (strcmp(name, "modifiedAt") == 0) ? &modifiedSeen : NULL;

    if ((seenP != NULL) && (*seenP == true))
      corTreeChildRemove(subAttrP, mP);
    else if (seenP != NULL)
    {
      int64_t ns = (mP->type == CorString) ? ldIsoToNanoseconds(mP->value.s) : 0;

      *seenP = true;
      if (ns > 0)
      {
        mP->type    = CorInt;
        mP->value.i = ns;
      }
    }

    mP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// metadataKeep - NGSIv2's update leaves the metadata it does not name: those of the attribute as stored (oldAttrP)
//                that the new one (newAttrP) has not, moved into it - its sub-attributes, unitCode and observedAt. The
//                metadata unitCode is NGSI-LD's unitCode or the sub-attribute v2UnitCodeToLd makes: one metadata, and
//                moved as v2UnitCodeToLd puts it on the new attribute's type.
//
static void metadataKeep(CorNode* newAttrP, CorNode* oldAttrP)
{
  bool     newHasUnit = (corTreeLookup(newAttrP, "unitCode") != NULL) || (corTreeLookup(newAttrP, "https://uri.fiware.org/ns/v2#unitCode") != NULL);
  CorNode* memberP    = oldAttrP->value.head;

  while (memberP != NULL)
  {
    CorNode* nextP  = memberP->next;
    int      termId = ldTermId(memberP);
    bool     isUnit = (termId == CorTermUnitCode) || ((memberP->name != NULL) && (strcmp(memberP->name, "https://uri.fiware.org/ns/v2#unitCode") == 0));
    bool     isMd   = isUnit || (termId == CorTermObservedAt) || ((memberP->type == CorObject) && (v2LdValueKeyIs(memberP) == false));

    if ((isMd == false) || ((isUnit == true) && (newHasUnit == true)) || ((isUnit == false) && (corTreeLookup(newAttrP, memberP->name) != NULL)))
    {
      memberP = nextP;
      continue;
    }

    corTreeChildRemove(oldAttrP, memberP);

    if (isUnit == true)
    {
      //
      // The unitCode's value (and NGSIv2 type) as the update would have written it: v2UnitCodeToLd decides where it goes
      //
      CorNode* valueP = memberP;
      CorNode* vtP    = NULL;

      if (memberP->type == CorObject)
      {
        valueP = corTreeLookup(memberP, "value");
        vtP    = corTreeLookup(memberP, "valueType");
        if (valueP != NULL)
          corTreeChildRemove(memberP, valueP);
      }

      if (valueP != NULL)
      {
        const char* v2Type = ((vtP != NULL) && (vtP->type == CorString)) ? corLdCompact(corLdCoreContext(), vtP->value.s, corRest.kallocP) : v2TypeOf("Property", valueP);

        v2UnitCodeToLd(newAttrP, v2Type, valueP, corRest.kallocP);
      }
    }
    else
    {
      if (memberP->type == CorObject)
        sysTimesToStore(memberP);
      corTreeChildAdd(newAttrP, memberP);
    }

    memberP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// nameListError - NGSIv2's 422 naming attributes: "<what>: E/T - [ A, B ]" (the type only if the request has one).
//                 Some of the update written: PartialUpdate, none: Unprocessable.
//
static void nameListError(const char* what, char** namesV, int nameN, bool partial)
{
  const char* entityId = corRest.in.wildcard[0];
  const char* type     = corNgsild.type;
  int         len      = strlen(what) + strlen(entityId) + ((type != NULL) ? strlen(type) : 0) + sizeof(": / - [  ]");

  for (int ix = 0; ix < nameN; ix++)
    len += strlen(namesV[ix]) + 2;

  char* detail = corAlloc(corRest.kallocP, len);
  int   dIx    = 0;
  int   n      = strlen(what);

  memcpy(detail, what, n);                                  dIx += n;
  memcpy(&detail[dIx], ": ", 2);                             dIx += 2;
  n = strlen(entityId);
  memcpy(&detail[dIx], entityId, n);                         dIx += n;

  if (type != NULL)
  {
    detail[dIx++] = '/';
    n = strlen(type);
    memcpy(&detail[dIx], type, n);                           dIx += n;
  }

  memcpy(&detail[dIx], " - [ ", 5);                         dIx += 5;

  for (int ix = 0; ix < nameN; ix++)
  {
    if (ix > 0)
    {
      memcpy(&detail[dIx], ", ", 2);
      dIx += 2;
    }

    n = strlen(namesV[ix]);
    memcpy(&detail[dIx], namesV[ix], n);                     dIx += n;
  }

  memcpy(&detail[dIx], " ]", 3);

  ldError(422, (partial == true) ? "PartialUpdate" : LD_ERROR_BAD_REQUEST_DATA, "Unprocessable", "%s", detail);
}



// -----------------------------------------------------------------------------
//
// attrsWrite - the NGSI-LD attributes attrsP (an object, names expanded) written to the entity {entityId}, by NGSI-LD's
//              Append Entity Attributes, overwriting: each replaces the attribute of its name, whole. 204.
//
static void attrsWrite(CorNode* attrsP)
{
  corRest.in.requestTree = attrsP;
  corNgsild.noOverwrite  = false;

  postEntityAttrs();
}



// -----------------------------------------------------------------------------
//
// V2AttrsMode - what an update does with the attributes it names that the entity has, and those it has not
//
typedef enum V2AttrsMode
{
  V2AttrsUpsert,     // POST /attrs:                  updated or appended
  V2AttrsAppend,     // POST /attrs?options=append:   appended; one that exists is an error
  V2AttrsUpdate      // PATCH /attrs:                 updated; one that does not exist is an error
} V2AttrsMode;



// -----------------------------------------------------------------------------
//
// V2UpdateResult - what attrsUpdateRun did: the attributes it could not write (their names compacted), and whether
//                  it wrote any
//
typedef struct V2UpdateResult
{
  char** namesV;
  int    nameN;
  bool   written;
} V2UpdateResult;



// -----------------------------------------------------------------------------
//
// attrsClassify - the attributes attrsP of an update against the entity as it is (entityP, API form, names expanded):
//                 which exist, and the metadata of each, that an update keeps unless it names them (or
//                 options=overrideMetadata: the update's replace them). An attribute that may not be written (mode) is
//                 taken out of attrsP and named in resultP. false: none left to write.
//
static bool attrsClassify(V2AttrsMode mode, CorNode* entityP, CorNode* attrsP, V2UpdateResult* resultP)
{
  bool   overrideMd = v2OptionIs("overrideMetadata");
  int    attrN      = 0;
  int    errorN     = 0;
  char** errorV;

  for (CorNode* attrP = attrsP->value.head; attrP != NULL; attrP = attrP->next)
  {
    if (ldTermId(attrP) != CorTermId)                       // a batch fragment's id: no attribute
      attrN++;
  }

  errorV = (char**) corAlloc(corRest.kallocP, (attrN + 1) * sizeof(char*));

  CorNode* attrP = attrsP->value.head;

  while (attrP != NULL)
  {
    CorNode* nextP  = attrP->next;

    if (ldTermId(attrP) == CorTermId)
    {
      attrP = nextP;
      continue;
    }

    CorNode* oldP   = (ldTermId(attrP) == CorTermExpiresAt) ? NULL : corTreeLookup(entityP, attrP->name);
    bool     exists = (oldP != NULL);

    if ((ldTermId(attrP) != CorTermExpiresAt) &&
        (((mode == V2AttrsAppend) && (exists == true)) || ((mode == V2AttrsUpdate) && (exists == false))))
    {
      errorV[errorN++] = (char*) corLdCompact(corNgsild.contextP, attrP->name, corRest.kallocP);
      corTreeChildRemove(attrsP, attrP);
    }
    else if ((exists == true) && (overrideMd == false) && (oldP->type == CorObject))
      metadataKeep(attrP, oldP);

    attrP = nextP;
  }

  resultP->namesV = errorV;
  resultP->nameN  = errorN;

  return ((errorN == 0) || (errorN < attrN));
}



// -----------------------------------------------------------------------------
//
// valueAttrMake - the NGSI-LD attribute {attrName} that PUT .../value writes: the value valueP, on the NGSIv2 type of
//                 the attribute as stored (oldP, API form - a copy made NGSIv2's). NULL: an error - raised.
//
static CorNode* valueAttrMake(CorNode* oldP, CorNode* valueP)
{
  V2Projection projection;
  CorNode*     copyP = corTreeObject(corRest.kallocP, NULL);

  v2ProjectionGet(&projection, corRest.kallocP);
  corTreeChildAdd(copyP, corTreeClone(corRest.kallocP, oldP));
  v2EntityFromLd(copyP, false, &projection, corRest.kallocP);

  //
  // The type short, as a client writes it: one that came from the attribute's valueType is expanded here, and v2AttrToLd
  // knows geo:point, DateTime and Relationship by their names
  //
  CorNode*    v2TypeP = corTreeLookup(copyP->value.head, "type");    // the copy: oldP keeps its metadata for metadataKeep
  CorNode*    v2AttrP = corTreeObject(corRest.kallocP, corRest.in.wildcard[1]);
  const char* v2Type  = corLdCompact(corNgsild.contextP, v2TypeP->value.s, corRest.kallocP);

  corTreeChildAdd(v2AttrP, corTreeString(corRest.kallocP, "type", (v2Type != NULL) ? v2Type : v2TypeP->value.s));

  corTreeChildAdd(v2AttrP, valueP);

  return v2AttrToLd(v2AttrP, false, corRest.kallocP);
}



// -----------------------------------------------------------------------------
//
// V2UpdateHookCtx - attrsUpdateHook's: the update's mode, its result, and whether the hook let the write go ahead
//
typedef struct V2UpdateHookCtx
{
  V2AttrsMode     mode;
  V2UpdateResult* resultP;
  bool            write;
  bool            one;       // PUT /attrs/{attrName}[/value]: the one attribute of the update, that has to exist
  bool            keepMd;    //   and its metadata kept
  CorNode*        valueP;    //   PUT .../value: the value - the attribute made of it on the stored one's type
} V2UpdateHookCtx;



// -----------------------------------------------------------------------------
//
// oneAttrCheck - PUT /attrs/{attrName}[/value] against the entity as it is (entityP, API form): the attribute
//                (attrsP's one) has to exist - else 404. PUT .../value: the attribute in attrsP, a placeholder, made
//                the one the value gives on the stored attribute's type (expanded and checked, as the routine checked
//                the placeholder). The metadata the update does not name kept (keepMd). false: an error - raised.
//
static bool oneAttrCheck(V2UpdateHookCtx* cP, CorNode* entityP, CorNode* attrsP)
{
  CorNode* attrP = attrsP->value.head;
  CorNode* oldP  = corTreeLookup(entityP, attrP->name);

  if (oldP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Not Found", "The entity does not have such an attribute");
    return false;
  }

  if (cP->valueP != NULL)
  {
    CorNode* ldAttrP = valueAttrMake(oldP, cP->valueP);

    if (ldAttrP == NULL)
      return false;

    CorNode* newAttrsP = corTreeObject(corRest.kallocP, NULL);

    ldNodeRename(ldAttrP, corRest.in.wildcard[1]);
    corTreeChildAdd(newAttrsP, ldAttrP);
    corNgsild.contextP = corLdExpandTree(newAttrsP, corNgsild.contextP, corRest.kallocP);

    if (ldCheckEntity(newAttrsP, LdOpAppendAttrs, NULL, &corRest.kalloc) == false)
      return false;

    CorNode* placeP = attrP;

    attrP = newAttrsP->value.head;
    corTreeChildRemove(newAttrsP, attrP);
    corTreeChildRemove(attrsP, placeP);
    corTreeChildAdd(attrsP, attrP);
  }

  if ((cP->keepMd == true) && (oldP->type == CorObject))
    metadataKeep(attrP, oldP);

  return true;
}



// -----------------------------------------------------------------------------
//
// attrsUpdateHook - Append Entity Attributes' word on the update (corNgsild.attrsAppendHook): the entity it read
//                   (storedP, storage form) within the Fiware-ServicePath, and the attributes classified against it
//
static bool attrsUpdateHook(void* ctxP, CorNode* storedP, CorNode* attrsP)
{
  V2UpdateHookCtx* cP = (V2UpdateHookCtx*) ctxP;

  if (v2ScopeIn(storedP) == false)
    return false;

  CorNode* entityP = corTreeClone(corRest.kallocP, storedP);   // the routine goes on with storedP as it is

  ldEntityToApiTimesKept(entityP, &corRest.kalloc);

  cP->write = (cP->one == true) ? oneAttrCheck(cP, entityP, attrsP) : attrsClassify(cP->mode, entityP, attrsP, cP->resultP);

  return cP->write;
}



// -----------------------------------------------------------------------------
//
// hookedWrite - the attributes attrsP written by Append Entity Attributes, its read of the entity given to
//               attrsUpdateHook (ctxP). false: an error - raised.
//
static bool hookedWrite(V2UpdateHookCtx* ctxP, CorNode* attrsP)
{
  if (v2ScopeSet(true) == false)
    return false;

  corNgsild.attrsAppendHook    = attrsUpdateHook;
  corNgsild.attrsAppendHookCtx = ctxP;

  attrsWrite(attrsP);

  corNgsild.attrsAppendHook    = NULL;
  corNgsild.attrsAppendHookCtx = NULL;

  return (corRest.out.problemType == NULL);
}



// -----------------------------------------------------------------------------
//
// attrsUpdateRun - the NGSI-LD attributes attrsP (names expanded) written to the entity {entityId} (wildcard 0)
//
// The entity as it is decides which attributes are written and with what metadata (attrsClassify); they are written
// whole by Append Entity Attributes (attrsWrite). With no registration in the broker, the entity Append Entity
// Attributes reads is the one classified against (attrsUpdateHook) - one read; else the update's attributes are first
// retrieved by NGSI-LD's Retrieve Entity, which asks the registrations too.
// false: the entity is not there (404) or another error - raised.
//
static bool attrsUpdateRun(V2AttrsMode mode, CorNode* attrsP, V2UpdateResult* resultP)
{
  resultP->namesV  = NULL;
  resultP->nameN   = 0;
  resultP->written = false;

  if (ldRegCacheItemsTotal() == 0)
  {
    V2UpdateHookCtx ctx = { mode, resultP, false, false, false, NULL };

    if (hookedWrite(&ctx, attrsP) == false)
      return false;

    resultP->written = ctx.write;
    return true;
  }

  CorNode* entityP = entityRetrieve(attrNamesOf(attrsP));

  if (entityP == NULL)
    return false;

  if (attrsClassify(mode, entityP, attrsP, resultP) == false)   // nothing to write
    return true;

  attrsWrite(attrsP);
  resultP->written = (corRest.out.problemType == NULL);

  return (corRest.out.problemType == NULL);
}



// -----------------------------------------------------------------------------
//
// attrsUpdate - POST and PATCH /v2/entities/{entityId}/attrs
//
// The body's attributes made NGSI-LD's (v2AttrsToLd) and written (attrsUpdateRun). An attribute that may not be
// written is the error, after the others are written: PartialUpdate - or, none written, Unprocessable.
//
static bool attrsUpdate(V2AttrsMode mode)
{
  if ((v2FeaturesCheck() == false) || (v2TenantSet(true) == false))
    return true;

  CorNode* attrsP = corRest.in.requestTree;

  if (v2AttrsToLd(attrsP, v2OptionIs("keyValues"), corRest.kallocP) == false)
    return true;

  corNgsild.format   = LdFormatNormalized;                     // keyValues was NGSIv2's: the body is normalized now
  corNgsild.contextP = corLdExpandTree(attrsP, corNgsild.contextP, corRest.kallocP);

  V2UpdateResult result;

  if (attrsUpdateRun(mode, attrsP, &result) == false)
    return true;

  if (result.nameN > 0)
    nameListError((mode == V2AttrsAppend) ? "one or more of the attributes in the request already exist" : "do not exist", result.namesV, result.nameN, result.written);

  return true;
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
  // upsert, and the entity exists: its attributes updated or appended as POST /attrs does (their metadata kept) - not
  // its id, type or scope (the entity must be in the Fiware-ServicePath: else 404)
  //
  V2UpdateResult result;

  corTreeChildRemove(appendP, corTreeLookup(appendP, "id"));
  corTreeChildRemove(appendP, corTreeLookup(appendP, "type"));
  CorNode* scopeP = corTreeLookup(appendP, "scope");

  if (scopeP != NULL)
    corTreeChildRemove(appendP, scopeP);

  outReset(headerCount);
  corRest.in.wildcard[0] = (char*) entityId;

  attrsUpdateRun(V2AttrsUpsert, appendP, &result);

  return true;
}



// -----------------------------------------------------------------------------
//
// v2PostEntityAttrs - POST /v2/entities/{entityId}/attrs
//
bool v2PostEntityAttrs(void)
{
  return attrsUpdate(v2OptionIs("append") ? V2AttrsAppend : V2AttrsUpsert);
}



// -----------------------------------------------------------------------------
//
// v2PatchEntityAttrs - PATCH /v2/entities/{entityId}/attrs
//
bool v2PatchEntityAttrs(void)
{
  return attrsUpdate(V2AttrsUpdate);
}



// -----------------------------------------------------------------------------
//
// attrsReplaceRun - the attributes of the entity {entityId} (wildcard 0) replaced by attrsP (NGSI-LD, names expanded):
//                   NGSI-LD's Replace Entity, the entity's id, type and scope (its Fiware-ServicePath) those it has.
//                   false: the entity is not there (404), or another error - raised.
//
static bool attrsReplaceRun(CorNode* attrsP)
{
  char*    noAttrsV[2] = { (char*) "@none", NULL };          // the id, type and scope only
  CorNode* entityP     = entityRetrieve(noAttrsV);

  if (entityP == NULL)
    return false;

  CorNode* scopeP = corTreeLookup(entityP, "scope");
  CorNode* typeP  = corTreeLookup(entityP, "type");

  if (scopeP != NULL)
  {
    corTreeChildRemove(entityP, scopeP);
    corTreeChildAdd(attrsP, scopeP);
  }

  corTreeChildRemove(entityP, typeP);
  typeP->next = attrsP->value.head;                           // id, type, then the attributes
  attrsP->value.head = typeP;
  if (attrsP->value.tail == NULL)
    attrsP->value.tail = typeP;

  CorNode* idP = corTreeString(corRest.kallocP, "id", corRest.in.wildcard[0]);

  idP->next = attrsP->value.head;
  attrsP->value.head = idP;

  corRest.in.requestTree = attrsP;
  replaceEntity();

  return (corRest.out.problemType == NULL);
}



// -----------------------------------------------------------------------------
//
// v2PutEntityAttrs - PUT /v2/entities/{entityId}/attrs
//
// The entity's attributes replaced by the body's (attrsReplaceRun).
//
bool v2PutEntityAttrs(void)
{
  if ((v2FeaturesCheck() == false) || (v2TenantSet(true) == false))
    return true;

  CorNode* attrsP = corRest.in.requestTree;

  if (v2AttrsToLd(attrsP, v2OptionIs("keyValues"), corRest.kallocP) == false)
    return true;

  corNgsild.format   = LdFormatNormalized;
  corNgsild.contextP = corLdExpandTree(attrsP, corNgsild.contextP, corRest.kallocP);

  attrsReplaceRun(attrsP);

  return true;
}



// -----------------------------------------------------------------------------
//
// attrReplace - the attribute {attrName} of the entity {entityId} replaced by the NGSI-LD attribute ldAttrP (not yet
//               expanded), its metadata kept unless keepMd is false; the attribute must exist (else NGSIv2's 404).
//               entityP: the entity as retrieved, projected on the attribute - NULL: retrieved here.
//
static void attrReplace(CorNode* ldAttrP, bool keepMd, CorNode* entityP)
{
  CorNode* attrsP = corTreeObject(corRest.kallocP, NULL);

  ldNodeRename(ldAttrP, corRest.in.wildcard[1]);
  corTreeChildAdd(attrsP, ldAttrP);

  corNgsild.format   = LdFormatNormalized;
  corNgsild.contextP = corLdExpandTree(attrsP, corNgsild.contextP, corRest.kallocP);

  ldAttrP = attrsP->value.head;

  if ((entityP == NULL) && (ldRegCacheItemsTotal() == 0))      // the entity Append Entity Attributes reads: attrsUpdateHook
  {
    V2UpdateHookCtx ctx = { V2AttrsUpdate, NULL, false, true, keepMd, NULL };

    hookedWrite(&ctx, attrsP);
    return;
  }

  if ((entityP == NULL) && ((entityP = entityRetrieve(attrNamesOf(attrsP))) == NULL))
    return;

  CorNode* oldP = corTreeLookup(entityP, ldAttrP->name);

  if (oldP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Not Found", "The entity does not have such an attribute");
    return;
  }

  if ((keepMd == true) && (oldP->type == CorObject))
    metadataKeep(ldAttrP, oldP);

  attrsWrite(attrsP);
}



// -----------------------------------------------------------------------------
//
// v2PutEntityAttr - PUT /v2/entities/{entityId}/attrs/{attrName}
//
bool v2PutEntityAttr(void)
{
  if ((v2FeaturesCheck() == false) || (v2TenantSet(true) == false))
    return true;

  CorNode* v2AttrP = corRest.in.requestTree;

  if ((v2AttrP == NULL) || (v2AttrP->type != CorObject))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "the attribute must be a JSON object");
    return true;
  }

  ldNodeRename(v2AttrP, corRest.in.wildcard[1]);

  CorNode* ldAttrP = v2AttrToLd(v2AttrP, false, corRest.kallocP);

  if (ldAttrP != NULL)
    attrReplace(ldAttrP, v2OptionIs("overrideMetadata") == false, NULL);

  return true;
}



// -----------------------------------------------------------------------------
//
// textValue - a text/plain attribute value, as NGSIv2 reads one: "..." a string, true/false, null (also capitalized
//             or upper case), a number; anything else a 400
//
static CorNode* textValue(void)
{
  char* text = corRest.in.payload;
  int   len  = corRest.in.payloadSize;

  if (text[0] == '"')
  {
    if ((len < 2) || (text[len - 1] != '"'))
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "Missing citation-mark at end of string");
      return NULL;
    }

    char* s = corAlloc(corRest.kallocP, len - 1);

    memcpy(s, &text[1], len - 2);
    s[len - 2] = 0;

    return corTreeString(corRest.kallocP, "value", s);
  }

  if ((strcmp(text, "true") == 0) || (strcmp(text, "True") == 0) || (strcmp(text, "TRUE") == 0))
    return corTreeBoolean(corRest.kallocP, "value", true);

  if ((strcmp(text, "false") == 0) || (strcmp(text, "False") == 0) || (strcmp(text, "FALSE") == 0))
    return corTreeBoolean(corRest.kallocP, "value", false);

  if ((strcmp(text, "null") == 0) || (strcmp(text, "Null") == 0) || (strcmp(text, "NULL") == 0))
    return corTreeNull(corRest.kallocP, "value");

  double d;

  if (v2NumberParse(text, len, &d, NULL) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "attribute value type not recognized");
    return NULL;
  }

  return corTreeFloat(corRest.kallocP, "value", d);
}



// -----------------------------------------------------------------------------
//
// v2PutEntityAttrValue - PUT /v2/entities/{entityId}/attrs/{attrName}/value
//
// The new value, as JSON (an object or an array) or as text/plain (textValue). The attribute keeps its NGSIv2 type and
// its metadata: it is retrieved, made NGSIv2's for its type, and written again with the new value.
//
bool v2PutEntityAttrValue(void)
{
  if ((v2FeaturesCheck() == false) || (v2TenantSet(true) == false))
    return true;

  CorNode* valueP = corRest.in.requestTree;

  if (valueP == NULL)
  {
    if ((corRest.in.payload == NULL) || (corRest.in.payloadSize == 0) || ((valueP = textValue()) == NULL))
    {
      if (corRest.out.problemType == NULL)
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "the value is missing");
      return true;
    }
  }
  else if ((valueP->type != CorObject) && (valueP->type != CorArray))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "Neither JSON Object nor JSON Array for attribute::value");
    return true;
  }

  ldNodeRename(valueP, "value");

  //
  // The attribute's NGSIv2 type: the stored attribute made NGSIv2's (a copy)
  //
  corNgsild.format = LdFormatNormalized;

  if (ldRegCacheItemsTotal() == 0)
  {
    //
    // The attribute is made in attrsUpdateHook, on the stored one Append Entity Attributes reads - a placeholder of
    // its name until then
    //
    CorNode* attrsP = corTreeObject(corRest.kallocP, NULL);
    CorNode* placeP = corTreeObject(corRest.kallocP, corRest.in.wildcard[1]);

    corTreeChildAdd(placeP, corTreeString(corRest.kallocP, "type", "Property"));
    corTreeChildAdd(placeP, corTreeBoolean(corRest.kallocP, "value", true));
    corTreeChildAdd(attrsP, placeP);

    corNgsild.contextP = corLdExpandTree(attrsP, corNgsild.contextP, corRest.kallocP);

    V2UpdateHookCtx ctx = { V2AttrsUpdate, NULL, false, true, true, valueP };

    hookedWrite(&ctx, attrsP);
    return true;
  }

  char*  attrName  = corLdExpand(corNgsild.contextP, corRest.in.wildcard[1], corRest.kallocP, NULL, NULL);
  char*  attrsV[2] = { (attrName != NULL) ? attrName : corRest.in.wildcard[1], NULL };

  CorNode* entityP = entityRetrieve(attrsV);

  if (entityP == NULL)
    return true;

  CorNode* oldP = corTreeLookup(entityP, attrsV[0]);

  if (oldP == NULL)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Not Found", "The entity does not have such an attribute");
    return true;
  }

  CorNode* ldAttrP = valueAttrMake(oldP, valueP);

  if (ldAttrP == NULL)
    return true;

  //
  // Written as PUT /attrs/{attrName} writes, keeping the metadata
  //
  attrReplace(ldAttrP, true, entityP);

  return true;
}



// -----------------------------------------------------------------------------
//
// v2DeleteEntityAttr - DELETE /v2/entities/{entityId}/attrs/{attrName}
//
// NGSI-LD's Delete Attribute; an attribute the entity has not is NGSIv2's 404 "The entity does not have such an
// attribute". With a Fiware-ServicePath (but "/#"), the entity must be in it (a retrieve first, as v2DeleteEntity).
//
bool v2DeleteEntityAttr(void)
{
  if ((v2FeaturesCheck() == false) || (v2TenantSet(true) == false))
    return true;

  const char* servicePath = v2HeaderValue("Fiware-ServicePath");

  if ((servicePath != NULL) && (servicePath[0] != 0) && (strcmp(servicePath, "/#") != 0))
  {
    char* noAttrsV[2] = { (char*) "@none", NULL };

    if (entityRetrieve(noAttrsV) == NULL)
      return true;
  }

  deleteEntityAttr();

  if ((corRest.out.httpStatusCode == 404) && (corRest.out.problemTitle != NULL) && (strncmp(corRest.out.problemTitle, "Attribute", 9) == 0))
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Not Found", "The entity does not have such an attribute");

  return true;
}



// -----------------------------------------------------------------------------
//
// V2Action - POST /v2/op/update's actionType
//
typedef enum V2Action
{
  V2ActionAppend,          // POST /v2/entities, or POST /attrs when the entity exists
  V2ActionAppendStrict,    // POST /v2/entities, or POST /attrs?options=append when the entity exists
  V2ActionUpdate,          // PATCH /attrs
  V2ActionDelete,          // DELETE /v2/entities/{id} (no attributes), else DELETE /attrs/{name} for each
  V2ActionReplace          // PUT /attrs
} V2Action;



// -----------------------------------------------------------------------------
//
// V2BatchItem - one entity of POST /v2/op/update or /v2/op/notify: what to do with it, its id, its type as the request gives it (NULL: none), its body made
//               NGSI-LD's - and, after it ran, what failed: the attributes it names (nameN), or the entity itself
//               (notFound)
//
typedef struct V2BatchItem
{
  V2Action    action;
  const char* id;
  const char* type;
  CorNode*    treeP;
  char**      namesV;
  int         nameN;
  bool        notFound;
} V2BatchItem;



// -----------------------------------------------------------------------------
//
// typeSelect - the entity's type selects as the URL parameter type does (NULL: any type)
//
static void typeSelect(const char* type)
{
  corNgsild.type     = (char*) type;
  corNgsild.typeExpr = NULL;
  corNgsild.typeV    = NULL;

  if (type == NULL)
    return;

  corNgsild.typeExpr = ldTypeExprParse(type, &corRest.kalloc);

  if ((corNgsild.typeExpr != NULL) && (corNgsild.typeExpr->isSimple))
  {
    int n = corNgsild.typeExpr->groupCount;

    corNgsild.typeV = (char**) corAlloc(corRest.kallocP, (n + 1) * sizeof(char*));

    for (int ix = 0; ix < n; ix++)
      corNgsild.typeV[ix] = corNgsild.typeExpr->groupV[ix].typeV[0];

    corNgsild.typeV[n] = NULL;
  }
}



// -----------------------------------------------------------------------------
//
// attrsDeleteRun - the attributes named in namesP (NGSIv2 short names; their values do not matter) deleted from the
//                  entity {entityId} (wildcard 0), each by NGSI-LD's Delete Attribute. One the entity has not is named
//                  in resultP. false: the entity is not there (404) or another error - raised.
//
static bool attrsDeleteRun(CorNode* namesP, V2UpdateResult* resultP)
{
  int n = 0;

  for (CorNode* nameP = namesP->value.head; nameP != NULL; nameP = nameP->next)
    n++;

  char** longV = (char**) corAlloc(corRest.kallocP, (n + 1) * sizeof(char*));
  int    ix    = 0;

  for (CorNode* nameP = namesP->value.head; nameP != NULL; nameP = nameP->next)
    longV[ix++] = corLdExpand(corNgsild.contextP, nameP->name, corRest.kallocP, NULL, NULL);
  longV[ix] = NULL;

  resultP->namesV  = (char**) corAlloc(corRest.kallocP, (n + 1) * sizeof(char*));
  resultP->nameN   = 0;
  resultP->written = false;

  CorNode* entityP = entityRetrieve(longV);

  if (entityP == NULL)
    return false;

  int headerCount = corRest.out.headerCount;

  ix = 0;
  for (CorNode* nameP = namesP->value.head; nameP != NULL; nameP = nameP->next, ix++)
  {
    if (corTreeLookup(entityP, longV[ix]) == NULL)
    {
      resultP->namesV[resultP->nameN++] = nameP->name;
      continue;
    }

    corRest.in.wildcard[1] = nameP->name;
    deleteEntityAttr();

    if (corRest.out.problemType != NULL)
      return false;

    outReset(headerCount);
    resultP->written = true;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// batchEntityToLd - entity ix of POST /v2/op/update checked and made NGSI-LD's (itemP), before anything is written:
//                   for append and appendStrict the entity to create; else its attributes (id and type taken out) -
//                   for delete only their names count. false: the 400 is set
//
static bool batchEntityToLd(CorNode* entityP, V2Action action, bool keyValues, V2BatchItem* itemP)
{
  if (entityP->type != CorObject)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "the entity must be a JSON object");
    return false;
  }

  CorNode* idP   = corTreeLookup(entityP, "id");
  CorNode* typeP = corTreeLookup(entityP, "type");

  if ((idP == NULL) || (idP->type != CorString) || (idP->value.s[0] == 0))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "entity id: a non-empty string is mandatory");
    return false;
  }

  if (ldUriValid(idP->value.s) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "entity id '%s' is not a URI", idP->value.s);
    return false;
  }

  if ((typeP != NULL) && ((typeP->type != CorString) || (typeP->value.s[0] == 0)))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "entity type must be a non-empty string");
    return false;
  }

  if ((typeP != NULL) && (v2NameValid(typeP->value.s) == false))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "entity type '%s': not an NGSI-LD name - a letter, then letters, digits or '_' (TS 104 175 5.2.2.3), or an IRI", typeP->value.s);
    return false;
  }

  itemP->action   = action;
  itemP->id       = idP->value.s;
  itemP->type     = (typeP != NULL) ? typeP->value.s : NULL;
  itemP->treeP    = entityP;
  itemP->namesV   = NULL;
  itemP->nameN    = 0;
  itemP->notFound = false;

  if ((action == V2ActionAppend) || (action == V2ActionAppendStrict))
  {
    if (v2EntityToLd(entityP, keyValues, corRest.kallocP) == false)
      return false;

    return v2ScopeCreateSet(entityP);
  }

  corTreeChildRemove(entityP, idP);
  if (typeP != NULL)
    corTreeChildRemove(entityP, typeP);

  if (action != V2ActionDelete)
    return v2AttrsToLd(entityP, keyValues, corRest.kallocP);

  for (CorNode* nameP = entityP->value.head; nameP != NULL; nameP = nameP->next)
  {
    if (v2NameValid(nameP->name) == false)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "attribute name '%s': not an NGSI-LD name - a letter, then letters, digits or '_' (TS 104 175 5.2.2.3), or an IRI", nameP->name);
      return false;
    }
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// batchError - NGSIv2's error of POST /v2/op/update, naming every entity that failed:
//
//   "<what>: E1/T - [ A, B ], E2/T [entity itself]"
//
// as Orion words it: the type only if the request gave one; the first entity itself " - [entity itself]", a later
// one " [entity itself]". Some of the request written: 422 PartialUpdate; none, and every entity missing: 404
// NotFound; else 422 Unprocessable. Built here, not by ldError: the description has no length limit.
//
static void batchError(V2Action action, V2BatchItem* itemV, int itemN, bool written)
{
  const char* what        = (action == V2ActionAppendStrict) ? "one or more of the attributes in the request already exist: " : "do not exist: ";
  int         len         = strlen(what) + 1;
  bool        allNotFound = true;
  bool        first       = true;

  for (int ix = 0; ix < itemN; ix++)
  {
    V2BatchItem* iP = &itemV[ix];

    if ((iP->notFound == false) && (iP->nameN == 0))
      continue;

    len += strlen(iP->id) + ((iP->type != NULL) ? strlen(iP->type) + 1 : 0) + sizeof(", - [entity itself]");
    for (int nIx = 0; nIx < iP->nameN; nIx++)
      len += strlen(iP->namesV[nIx]) + 2;

    if (iP->notFound == false)
      allNotFound = false;
  }

  char* description = corAlloc(corRest.kallocP, len);
  int   dIx         = strlen(what);

  memcpy(description, what, dIx);

  for (int ix = 0; ix < itemN; ix++)
  {
    V2BatchItem* iP = &itemV[ix];

    if ((iP->notFound == false) && (iP->nameN == 0))
      continue;

    if (first == false)
    {
      memcpy(&description[dIx], ", ", 2);
      dIx += 2;
    }

    int n = strlen(iP->id);
    memcpy(&description[dIx], iP->id, n);                      dIx += n;

    if (iP->type != NULL)
    {
      description[dIx++] = '/';
      n = strlen(iP->type);
      memcpy(&description[dIx], iP->type, n);                  dIx += n;
    }

    if (iP->notFound == true)
    {
      if (first == true)
      {
        memcpy(&description[dIx], " - [entity itself]", sizeof(" - [entity itself]") - 1);
        dIx += sizeof(" - [entity itself]") - 1;
      }
      else
      {
        memcpy(&description[dIx], " [entity itself]", sizeof(" [entity itself]") - 1);
        dIx += sizeof(" [entity itself]") - 1;
      }
    }
    else
    {
      memcpy(&description[dIx], " - [ ", 5);                   dIx += 5;

      for (int nIx = 0; nIx < iP->nameN; nIx++)
      {
        if (nIx > 0)
        {
          memcpy(&description[dIx], ", ", 2);
          dIx += 2;
        }

        n = strlen(iP->namesV[nIx]);
        memcpy(&description[dIx], iP->namesV[nIx], n);         dIx += n;
      }

      memcpy(&description[dIx], " ]", 2);                      dIx += 2;
    }

    first = false;
  }

  description[dIx] = 0;

  const char* error  = (written == true) ? "PartialUpdate" : (allNotFound == true) ? "NotFound" : "Unprocessable";
  CorNode*    errorP = corTreeObject(corRest.kallocP, NULL);

  corTreeChildAdd(errorP, corTreeString(corRest.kallocP, "error", error));
  corTreeChildAdd(errorP, corTreeString(corRest.kallocP, "description", description));

  corRest.out.httpStatusCode = ((written == false) && (allNotFound == true)) ? 404 : 422;
  corRest.out.responseTree   = errorP;
}



// -----------------------------------------------------------------------------
//
// V2BatchHookCtx - batchUpdateHook's: the items of the batch, and for each what its fragment's classification gave
//
typedef struct V2BatchHookCtx
{
  V2BatchItem*    itemV;
  int             itemN;
  int             next;      // where the next fragment's item is looked for first: the batch goes in array order
  V2UpdateResult* resultV;
  bool*           foundV;    // the entity is there - its type the one asked for, in the service path
} V2BatchHookCtx;



// -----------------------------------------------------------------------------
//
// batchUpdateHook - Batch Entity Update's or Upsert's word on one fragment (corNgsild.attrsAppendHook): the entity
//                   their bulk read gave (storedP) of the item's type and in the service path - else the item is not
//                   found - and the attributes classified against it, as PATCH /attrs (update), POST /attrs (append)
//                   or POST /attrs?options=append (appendStrict) do. An append of an entity that is not there
//                   (storedP NULL) creates it, as given; of one that is, leaves its type and scope as they are.
//
static bool batchUpdateHook(void* ctxP, CorNode* storedP, CorNode* fragP)
{
  V2BatchHookCtx* cP  = (V2BatchHookCtx*) ctxP;
  CorNode*        idP = corTreeLookup(fragP, "id");
  int             ix  = -1;

  for (int n = 0; (idP != NULL) && (idP->type == CorString) && (n < cP->itemN); n++)
  {
    int candidate = (cP->next + n) % cP->itemN;

    if (strcmp(cP->itemV[candidate].id, idP->value.s) == 0)
    {
      ix       = candidate;
      cP->next = candidate + 1;
      break;
    }
  }

  if (ix < 0)
    return false;

  V2Action action = cP->itemV[ix].action;

  if (storedP == NULL)                                         // Upsert: the append creates the entity
  {
    cP->foundV[ix]          = true;
    cP->resultV[ix].written = true;
    return true;
  }

  typeSelect(cP->itemV[ix].type);
  bool selected = entityTypeSelected(storedP);
  typeSelect(NULL);

  if ((selected == false) || (v2ScopeMatch(storedP) == false))
    return false;

  cP->foundV[ix] = true;

  if (action != V2ActionUpdate)                                // an append to an entity that is there: its attributes
  {
    CorNode* typeP  = corTreeLookup(fragP, "type");
    CorNode* scopeP = corTreeLookup(fragP, "scope");

    if (typeP != NULL)
      corTreeChildRemove(fragP, typeP);
    if (scopeP != NULL)
      corTreeChildRemove(fragP, scopeP);
  }

  CorNode*    entityP = corTreeClone(corRest.kallocP, storedP);   // the routine goes on with storedP as it is
  V2AttrsMode mode    = (action == V2ActionUpdate) ? V2AttrsUpdate : (action == V2ActionAppend) ? V2AttrsUpsert : V2AttrsAppend;

  ldEntityToApiTimesKept(entityP, &corRest.kalloc);

  cP->resultV[ix].written = attrsClassify(mode, entityP, fragP, &cP->resultV[ix]);

  return cP->resultV[ix].written;
}



// -----------------------------------------------------------------------------
//
// batchOne - every item of the batch an update - or every one an append (append or appendStrict)
//
static bool batchOne(V2BatchItem* itemV, int itemN, bool* appendsP)
{
  bool updates = true;
  bool appends = true;

  for (int ix = 0; ix < itemN; ix++)
  {
    V2Action a = itemV[ix].action;

    if (a != V2ActionUpdate)
      updates = false;
    if ((a != V2ActionAppend) && (a != V2ActionAppendStrict))
      appends = false;
  }

  *appendsP = appends;
  return (updates == true) || (appends == true);
}



// -----------------------------------------------------------------------------
//
// idsUnique - no entity named twice in the batch (itemV)
//
static int idCompare(const void* aP, const void* bP)
{
  return strcmp(*(const char**) aP, *(const char**) bP);
}

static bool idsUnique(V2BatchItem* itemV, int itemN)
{
  const char** idV = (const char**) corAlloc(corRest.kallocP, itemN * sizeof(char*));

  for (int ix = 0; ix < itemN; ix++)
    idV[ix] = itemV[ix].id;

  qsort(idV, itemN, sizeof(char*), idCompare);

  for (int ix = 1; ix < itemN; ix++)
  {
    if (strcmp(idV[ix - 1], idV[ix]) == 0)
      return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// batchUpdateRun - an op/update of updates only - or appends only - each entity once, no registration in the broker:
//                  one Batch Entity Update - or Upsert (?options=update), that creates the entities not there - one
//                  read and one write of all the entities, each fragment classified on the entity that read gave
//                  (batchUpdateHook). What each item did, in itemV, as the item-by-item run puts it; false: an error
//                  of the batch other than an entity not there - raised, as it is.
//
static bool batchUpdateRun(CorNode* entitiesP, V2BatchItem* itemV, int itemN, bool appends, bool* writtenP)
{
  if (v2ScopeSet(true) == false)
    return false;

  CorNode* bodyP = corTreeArray(corRest.kallocP, NULL);

  for (int ix = 0; ix < itemN; ix++)
  {
    CorNode* fragP = itemV[ix].treeP;

    corTreeChildRemove(entitiesP, fragP);                         // the v2 request's array is done with

    if (appends == false)                                         // an append's entity has its id, type and scope
      corTreeChildAdd(fragP, corTreeString(corRest.kallocP, "id", itemV[ix].id));

    corTreeChildAdd(bodyP, fragP);
  }

  V2BatchHookCtx ctx;

  ctx.itemV   = itemV;
  ctx.itemN   = itemN;
  ctx.next    = 0;
  ctx.resultV = (V2UpdateResult*) corAlloc(corRest.kallocP, itemN * sizeof(V2UpdateResult));
  ctx.foundV  = (bool*) corAlloc(corRest.kallocP, itemN * sizeof(bool));

  memset(ctx.resultV, 0, itemN * sizeof(V2UpdateResult));
  memset(ctx.foundV,  0, itemN * sizeof(bool));

  corRest.in.requestTree       = bodyP;
  corNgsild.noOverwrite        = false;
  corNgsild.upsertUpdate       = appends;
  corNgsild.attrsAppendHook    = batchUpdateHook;
  corNgsild.attrsAppendHookCtx = &ctx;

  if (appends == true)
    postEntityBatchUpsert();
  else
    postEntityBatchUpdate();

  corNgsild.attrsAppendHook    = NULL;
  corNgsild.attrsAppendHookCtx = NULL;
  corNgsild.upsertUpdate       = false;

  //
  // The batch's own errors: an entity not there is the item's (not found); any other is the request's
  //
  if ((corRest.out.problemType != NULL) && (corRest.out.httpStatusCode != 404))
    return false;

  CorNode* errorsP = ((corRest.out.responseTree != NULL) && (corRest.out.responseTree->type == CorObject)) ? corTreeLookup(corRest.out.responseTree, "errors") : NULL;

  for (CorNode* errP = (errorsP != NULL) ? errorsP->value.head : NULL; errP != NULL; errP = errP->next)
  {
    CorNode* errorP   = corTreeLookup(errP, "error");
    CorNode* statusP  = (errorP != NULL) ? corTreeLookup(errorP, "status") : NULL;
    CorNode* detailP  = (errorP != NULL) ? corTreeLookup(errorP, "detail") : NULL;
    int      status   = ((statusP != NULL) && (statusP->type == CorInt)) ? (int) statusP->value.i : 500;

    if (status != 404)
    {
      corRest.out.responseTree = NULL;                             // NGSI-LD's batch result
      ldError(status, LD_ERROR_INTERNAL_ERROR, "Batch Entity Update", "%s", ((detailP != NULL) && (detailP->type == CorString)) ? detailP->value.s : "error");
      return false;
    }
  }

  *writtenP = false;

  for (int ix = 0; ix < itemN; ix++)
  {
    itemV[ix].notFound = (ctx.foundV[ix] == false);
    itemV[ix].namesV   = ctx.resultV[ix].namesV;
    itemV[ix].nameN    = ctx.resultV[ix].nameN;

    if (ctx.resultV[ix].written == true)
      *writtenP = true;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// batchRun - the entities of entitiesP (itemN of them, non-empty) checked and made NGSI-LD's first - a 400 writes
//            nothing - then run in order, each as the single-entity request its action stands for (V2Action); an
//            entity that fails does not stop the others, and the failures are named together at the end (batchError).
//            Else successStatus.
//
//            actionOf (NULL: every entity is action) gives an entity's own action. notify (POST /v2/op/notify): an
//            entity to delete that is not there is no failure - the copy already has it gone
//
static void batchRun(V2Action action, V2Action (*actionOf)(CorNode* entityP), CorNode* entitiesP, int itemN, int successStatus, bool notify)
{
  bool         keyValues = v2OptionIs("keyValues");
  V2BatchItem* itemV     = (V2BatchItem*) corAlloc(corRest.kallocP, itemN * sizeof(V2BatchItem));
  int          ix        = 0;
  bool         creates   = false;

  for (CorNode* entityP = entitiesP->value.head; entityP != NULL; entityP = entityP->next, ix++)
  {
    V2Action a = (actionOf != NULL) ? actionOf(entityP) : action;

    if (batchEntityToLd(entityP, a, keyValues, &itemV[ix]) == false)
      return;

    if ((a == V2ActionAppend) || (a == V2ActionAppendStrict))
      creates = true;
  }

  corNgsild.format = LdFormatNormalized;                       // keyValues was NGSIv2's: the bodies are normalized now

  for (ix = 0; ix < itemN; ix++)
  {
    if (itemV[ix].action != V2ActionDelete)
      corNgsild.contextP = corLdExpandTree(itemV[ix].treeP, corNgsild.contextP, corRest.kallocP);
  }

  //
  // Each entity as NGSI-LD checks one, before any is written
  //
  for (ix = 0; ix < itemN; ix++)
  {
    V2Action a      = itemV[ix].action;
    bool     append = (a == V2ActionAppend) || (a == V2ActionAppendStrict);

    if ((a != V2ActionDelete) && (ldCheckEntity(itemV[ix].treeP, (append == true) ? LdOpCreateEntity : LdOpAppendAttrs, NULL, &corRest.kalloc) == false))
      return;
  }

  //
  // The tenant: an append creates it; else one that does not exist has none of the entities
  //
  corRest.in.wildcard[0] = (char*) itemV[0].id;

  if (creates == true)
  {
    if (v2TenantCreateSet() == false)
      return;
  }
  else if (v2TenantSet(true) == false)
  {
    if (corRest.out.httpStatusCode != 404)
      return;

    outReset(corRest.out.headerCount);

    if (notify == true)                                        // nothing to delete
    {
      corRest.out.httpStatusCode = successStatus;
      return;
    }

    for (ix = 0; ix < itemN; ix++)
      itemV[ix].notFound = true;

    batchError(action, itemV, itemN, false);
    return;
  }

  //
  // Updates only - or appends only - each entity once, no registration: all in one Batch Entity Update (or Upsert)
  //
  int  headerCount = corRest.out.headerCount;
  bool written     = false;
  bool failed      = false;
  bool appends     = false;

  if ((notify == false) && (ldRegCacheItemsTotal() == 0) && (batchOne(itemV, itemN, &appends) == true) && (idsUnique(itemV, itemN) == true))
  {
    if (batchUpdateRun(entitiesP, itemV, itemN, appends, &written) == false)
      return;

    outReset(headerCount);

    for (ix = 0; ix < itemN; ix++)
    {
      if ((itemV[ix].notFound == true) || (itemV[ix].nameN > 0))
        failed = true;
    }

    if (failed == true)
      batchError(action, itemV, itemN, written);
    else
      corRest.out.httpStatusCode = successStatus;

    return;
  }

  //
  // Each entity in order
  //

  for (ix = 0; ix < itemN; ix++)
  {
    V2BatchItem*   iP     = &itemV[ix];
    V2Action       a      = iP->action;
    V2UpdateResult result = { NULL, 0, false };
    bool           ok     = true;

    corRest.in.wildcard[0] = (char*) iP->id;
    typeSelect(iP->type);

    if ((a == V2ActionAppend) || (a == V2ActionAppendStrict))
    {
      CorNode* attrsP = corTreeClone(corRest.kallocP, iP->treeP);   // for an entity that exists: its attributes

      corRest.in.requestTree = iP->treeP;
      postEntities();

      if (corRest.out.httpStatusCode == 201)
        result.written = true;
      else if ((corRest.out.problemType != NULL) && (strcmp(corRest.out.problemType, LD_ERROR_ALREADY_EXISTS) == 0))
      {
        CorNode* scopeP = corTreeLookup(attrsP, "scope");

        corTreeChildRemove(attrsP, corTreeLookup(attrsP, "id"));
        corTreeChildRemove(attrsP, corTreeLookup(attrsP, "type"));
        if (scopeP != NULL)
          corTreeChildRemove(attrsP, scopeP);

        outReset(headerCount);
        ok = attrsUpdateRun((a == V2ActionAppend) ? V2AttrsUpsert : V2AttrsAppend, attrsP, &result);
      }
      else
        ok = false;
    }
    else if (a == V2ActionUpdate)
      ok = attrsUpdateRun(V2AttrsUpdate, iP->treeP, &result);
    else if (a == V2ActionReplace)
      ok = result.written = attrsReplaceRun(iP->treeP);
    else if (iP->treeP->value.head == NULL)                       // delete, no attributes: the entity
    {
      entityDeleteRun();
      ok = result.written = (corRest.out.problemType == NULL);
    }
    else
      ok = attrsDeleteRun(iP->treeP, &result);

    if ((ok == false) && (corRest.out.problemType != NULL))
    {
      if (corRest.out.httpStatusCode != 404)                       // no NGSIv2 batch error for it: as it is
        return;

      if ((notify == false) || (a != V2ActionDelete))
      {
        iP->notFound = true;
        failed       = true;
      }
    }

    if ((result.nameN > 0) && ((notify == false) || (a != V2ActionDelete)))   // a notification's: already gone, no failure
    {
      iP->namesV = result.namesV;
      iP->nameN  = result.nameN;
      failed     = true;
    }

    if (result.written == true)
      written = true;

    outReset(headerCount);
  }

  typeSelect(NULL);

  if (failed == true)
    batchError(action, itemV, itemN, written);
  else
    corRest.out.httpStatusCode = successStatus;
}



// -----------------------------------------------------------------------------
//
// v2PostOpUpdate - POST /v2/op/update
//
// { "actionType": "append" | "appendStrict" | "update" | "delete" | "replace", "entities": [ ... ] }
//
// Every entity is checked and made NGSI-LD's first: a 400 writes nothing. Then, in order, each runs as the single-
// entity request its actionType stands for (V2Action), and an entity that fails does not stop the others. The
// failures are named together at the end (batchError); else 204.
//
bool v2PostOpUpdate(void)
{
  if (v2FeaturesCheck() == false)
    return true;

  CorNode* bodyP = corRest.in.requestTree;

  if ((bodyP == NULL) || (bodyP->type != CorObject) || (corTreeLookup(bodyP, "entities") == NULL))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "Invalid JSON payload, mandatory field /entities/ not found");
    return true;
  }

  if (corTreeLookup(bodyP, "actionType") == NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "Invalid JSON payload, mandatory field /actionType/ not found");
    return true;
  }

  CorNode* entitiesP = NULL;
  V2Action action    = V2ActionAppend;

  for (CorNode* memberP = bodyP->value.head; memberP != NULL; memberP = memberP->next)
  {
    if (strcmp(memberP->name, "entities") == 0)
    {
      if (memberP->type != CorArray)
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "/entities/ must be a JSON array");
        return true;
      }

      entitiesP = memberP;
    }
    else if (strcmp(memberP->name, "actionType") == 0)
    {
      const char* s = (memberP->type == CorString) ? memberP->value.s : "";

      if      (strcmp(s, "append")       == 0)  action = V2ActionAppend;
      else if (strcmp(s, "appendStrict") == 0)  action = V2ActionAppendStrict;
      else if (strcmp(s, "update")       == 0)  action = V2ActionUpdate;
      else if (strcmp(s, "delete")       == 0)  action = V2ActionDelete;
      else if (strcmp(s, "replace")      == 0)  action = V2ActionReplace;
      else
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "invalid update action type: right ones are: append, appendStrict, delete, replace, update");
        return true;
      }
    }
    else
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "Unrecognized field in JSON payload: /%s/", memberP->name);
      return true;
    }
  }

  int itemN = 0;

  for (CorNode* entityP = entitiesP->value.head; entityP != NULL; entityP = entityP->next)
    itemN++;

  if (itemN == 0)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "empty entities vector");
    return true;
  }

  batchRun(action, NULL, entitiesP, itemN, 204, false);
  return true;
}



// -----------------------------------------------------------------------------
//
// builtinNameV - the builtin attributes (notifyAttrBuiltinV) and metadata (notifyMdBuiltinV) a notification may carry,
//                which no write takes: the broker's own, of the entity notified
//
static const char* notifyAttrBuiltinV[] = { "dateCreated", "dateModified", "dateDeleted", "alterationType", NULL };
static const char* notifyMdBuiltinV[]   = { "dateCreated", "dateModified", "dateDeleted", "previousValue", "actionType", NULL };

static bool nameIn(const char* name, const char** nameV)
{
  for (int ix = 0; nameV[ix] != NULL; ix++)
  {
    if (strcmp(name, nameV[ix]) == 0)
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// notifyEntityAction - the action of an entity of a notification's data, and the entity readied for it:
//
//   - its builtin alterationType entityDelete (normalized, or keyValues: the string): delete - the entity keeps its id
//     and type only, so the entity itself is deleted
//   - else append (an upsert, the attributes it has not kept), the builtin attributes and metadata taken out
//
static V2Action notifyEntityAction(CorNode* entityP)
{
  if (entityP->type != CorObject)
    return V2ActionAppend;                                     // batchEntityToLd refuses it

  CorNode* altP  = corTreeLookup(entityP, "alterationType");
  CorNode* valueP = altP;

  if ((altP != NULL) && (altP->type == CorObject))
    valueP = corTreeLookup(altP, "value");

  bool del = (valueP != NULL) && (valueP->type == CorString) && (strcmp(valueP->value.s, "entityDelete") == 0);

  CorNode* nextP;

  for (CorNode* attrP = entityP->value.head; attrP != NULL; attrP = nextP)
  {
    nextP = attrP->next;

    if ((strcmp(attrP->name, "id") == 0) || (strcmp(attrP->name, "type") == 0))
      continue;

    if ((del == true) || (nameIn(attrP->name, notifyAttrBuiltinV) == true))
    {
      corTreeChildRemove(entityP, attrP);
      continue;
    }

    CorNode* mdP = (attrP->type == CorObject) ? corTreeLookup(attrP, "metadata") : NULL;
    CorNode* mdNextP;

    for (CorNode* itemP = ((mdP != NULL) && (mdP->type == CorObject)) ? mdP->value.head : NULL; itemP != NULL; itemP = mdNextP)
    {
      mdNextP = itemP->next;

      if (nameIn(itemP->name, notifyMdBuiltinV) == true)
        corTreeChildRemove(mdP, itemP);
    }
  }

  return (del == true) ? V2ActionDelete : V2ActionAppend;
}



// -----------------------------------------------------------------------------
//
// attrDeletedIs - an attribute of a notified entity (normalized) the change deleted: its metadata actionType "delete"
//
static bool attrDeletedIs(CorNode* attrP)
{
  CorNode* mdP  = (attrP->type == CorObject) ? corTreeLookup(attrP, "metadata") : NULL;
  CorNode* atP  = ((mdP != NULL) && (mdP->type == CorObject)) ? corTreeLookup(mdP, "actionType") : NULL;
  CorNode* valP = ((atP != NULL) && (atP->type == CorObject)) ? corTreeLookup(atP, "value") : NULL;

  return (valP != NULL) && (valP->type == CorString) && (strcmp(valP->value.s, "delete") == 0);
}



// -----------------------------------------------------------------------------
//
// notifyDeletesSplit - the attributes a notification's entities had deleted (attrDeletedIs - their value null), taken
//                      out of them into deletesP: one entity (id, type, those attributes) for each, for
//                      POST /v2/op/update's delete. An entity deleted (alterationType entityDelete) is left as it is -
//                      it is deleted whole; one with nothing left but its builtins leaves dataP. Returns the entities
//                      in deletesP.
//
static int notifyDeletesSplit(CorNode* dataP, CorNode* deletesP)
{
  int      deleteN = 0;
  CorNode* nextP;

  for (CorNode* entityP = dataP->value.head; entityP != NULL; entityP = nextP)
  {
    nextP = entityP->next;

    if (entityP->type != CorObject)
      continue;

    CorNode* altP = corTreeLookup(entityP, "alterationType");
    CorNode* avP  = ((altP != NULL) && (altP->type == CorObject)) ? corTreeLookup(altP, "value") : altP;

    if ((avP != NULL) && (avP->type == CorString) && (strcmp(avP->value.s, "entityDelete") == 0))
      continue;

    CorNode* delP   = NULL;
    int      keptN  = 0;
    CorNode* attrNextP;

    for (CorNode* attrP = entityP->value.head; attrP != NULL; attrP = attrNextP)
    {
      attrNextP = attrP->next;

      if ((strcmp(attrP->name, "id") == 0) || (strcmp(attrP->name, "type") == 0))
        continue;

      if (attrDeletedIs(attrP) == false)
      {
        if (nameIn(attrP->name, notifyAttrBuiltinV) == false)
          keptN++;
        continue;
      }

      if (delP == NULL)
      {
        CorNode* idP   = corTreeLookup(entityP, "id");
        CorNode* typeP = corTreeLookup(entityP, "type");

        delP = corTreeObject(corRest.kallocP, NULL);
        if (idP != NULL)
          corTreeChildAdd(delP, corTreeClone(corRest.kallocP, idP));
        if (typeP != NULL)
          corTreeChildAdd(delP, corTreeClone(corRest.kallocP, typeP));
        corTreeChildAdd(deletesP, delP);
        deleteN++;
      }

      corTreeChildRemove(entityP, attrP);
      corTreeChildAdd(delP, attrP);
    }

    if ((delP != NULL) && (keptN == 0))
      corTreeChildRemove(dataP, entityP);
  }

  return deleteN;
}



// -----------------------------------------------------------------------------
//
// v2PostOpNotify - POST /v2/op/notify
//
// { "subscriptionId": "...", "data": [ ... ] } - an NGSIv2 notification (normalized, or keyValues with
// options=keyValues), as another broker's subscription sends it: each entity of data is upserted as POST /v2/op/update
// with actionType append does it (created, or its attributes added and overwritten; the attributes it has not are
// kept), so this broker keeps a copy of the other one's entities. An entity whose builtin alterationType is
// entityDelete is deleted (already gone: no failure); an attribute whose metadata actionType is "delete" (normalized)
// is deleted, after the upserts, as POST /v2/op/update's delete does it (already gone: no failure). The builtin
// attributes and metadata are not written.
// subscriptionId is not used. 200.
//
bool v2PostOpNotify(void)
{
  if (v2FeaturesCheck() == false)
    return true;

  CorNode* bodyP = corRest.in.requestTree;
  CorNode* dataP = NULL;

  if ((bodyP == NULL) || (bodyP->type != CorObject) || ((dataP = corTreeLookup(bodyP, "data")) == NULL))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "Invalid JSON payload, mandatory field /data/ not found");
    return true;
  }

  for (CorNode* memberP = bodyP->value.head; memberP != NULL; memberP = memberP->next)
  {
    if (strcmp(memberP->name, "data") == 0)
    {
      if (memberP->type != CorArray)
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "/data/ must be a JSON array");
        return true;
      }
    }
    else if (strcmp(memberP->name, "subscriptionId") == 0)
    {
      if (memberP->type != CorString)
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "/subscriptionId/ must be a string");
        return true;
      }
    }
    else
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "Unrecognized field in JSON payload: /%s/", memberP->name);
      return true;
    }
  }

  int itemN = 0;

  for (CorNode* entityP = dataP->value.head; entityP != NULL; entityP = entityP->next)
    itemN++;

  if (itemN == 0)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "empty entities vector");
    return true;
  }

  CorNode* deletesP = corTreeArray(corRest.kallocP, NULL);
  int      deleteN  = (v2OptionIs("keyValues") == true) ? 0 : notifyDeletesSplit(dataP, deletesP);   // keyValues: no metadata, no actionType

  //
  // The deletions run last, but one that is not right is a 400 before anything is written (checked on a copy: the check takes
  // the id and the type out)
  //
  for (CorNode* deleteP = deletesP->value.head; deleteP != NULL; deleteP = deleteP->next)
  {
    V2BatchItem item;

    if (batchEntityToLd(corTreeClone(corRest.kallocP, deleteP), V2ActionDelete, false, &item) == false)
      return true;
  }

  itemN = 0;
  for (CorNode* entityP = dataP->value.head; entityP != NULL; entityP = entityP->next)
    itemN++;

  if (itemN > 0)
    batchRun(V2ActionAppend, notifyEntityAction, dataP, itemN, 200, true);

  if ((deleteN > 0) && (corRest.out.problemType == NULL))
  {
    outReset(corRest.out.headerCount);
    batchRun(V2ActionDelete, NULL, deletesP, deleteN, 200, true);
  }

  return true;
}
