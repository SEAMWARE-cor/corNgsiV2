//
// FILE            v2EntityFromLd.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <string.h>                                     // strcmp, strncmp, strlen, strcpy
#include <ctype.h>                                      // tolower

#include "corAlloc/CorAlloc.h"                          // CorAlloc
#include "corAlloc/corAlloc.h"                          // corAlloc
#include "corTree/CorNode.h"                            // CorNode, Cor*
#include "corTree/corTreeBuilder.h"                     // corTreeObject, corTreeString, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeChildReplace.h"                // corTreeChildReplace
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corTree/corTreeClone.h"                       // corTreeClone
#include "corJsonld/corLdCompact.h"                     // corLdCompact
#include "corJsonld/corLdInit.h"                        // corLdCoreContext
#include "corNgsild/CorTerm.h"                          // CorTerm*
#include "corNgsild/ldTermId.h"                         // ldTermId, ldNodeRename
#include "corNgsild/LdVocab.h"                          // LD_VOCAB_NGSILD_NULL

#include "v2Builtins.h"                                 // V2Projection
#include "v2Geo.h"                                      // v2GeoValueFromLd
#include "v2EntityFromLd.h"                             // Own interface



// -----------------------------------------------------------------------------
//
// v2LdValueKeyIs -
//
bool v2LdValueKeyIs(CorNode* nodeP)
{
  switch (ldTermId(nodeP))
  {
  case CorTermValue:
  case CorTermObject:
  case CorTermLanguageMap:
  case CorTermValueList:
  case CorTermObjectList:
  case CorTermJson:
  case CorTermVocab:
  case CorTermDateTimeValue:
  case CorTermDateValue:
  case CorTermTimeValue:
    return true;
  default:
    return false;
  }
}



// -----------------------------------------------------------------------------
//
// v2TypeOf - the NGSIv2 attribute type of an NGSI-LD attribute that has no valueType
//
// valueP is the attribute's value member (value, object, json, dateTimeValue, ...), NULL if it has none.
//
// A Property is typed by its JSON value as NGSIv2 types it: Number, Text, Boolean, StructuredValue, None - and
// DateTime, Date or Time for an NGSI-LD typed value ({ "@type": "DateTime", "@value": ... }, dateTimeUnwrap). A
// GeoProperty is geo:json. A TemporalProperty is the time its value key holds: DateTime (dateTimeValue), Date
// (dateValue) or Time (timeValue). A JsonProperty is typed by its json as a Property by its value - JSON taken
// verbatim is how a migrated NGSIv2 value NGSI-LD has no Property for (null, an empty array inside) is kept. A
// ListRelationship is a Relationship: NGSIv2's names one entity or, its value an array, several. Every other attribute
// type keeps its NGSI-LD name (Relationship, LanguageProperty, ListProperty, ...).
//
const char* v2TypeOf(const char* ldType, CorNode* valueP)
{
  if (strcmp(ldType, "GeoProperty") == 0)
    return "geo:json";

  if (strcmp(ldType, "TemporalProperty") == 0)
  {
    switch ((valueP != NULL) ? ldTermId(valueP) : -1)
    {
    case CorTermDateTimeValue:  return "DateTime";
    case CorTermDateValue:      return "Date";
    case CorTermTimeValue:      return "Time";
    default:                    return ldType;
    }
  }

  if (strcmp(ldType, "ListRelationship") == 0)   // NGSIv2 has one Relationship type, for one entity or for several
    return "Relationship";

  if ((strcmp(ldType, "Property") != 0) && (strcmp(ldType, "JsonProperty") != 0))
    return ldType;

  if (valueP == NULL)
    return "None";

  switch (valueP->type)
  {
  case CorInt:
  case CorFloat:    return "Number";
  case CorString:   return "Text";
  case CorBoolean:  return "Boolean";
  case CorNull:     return "None";
  default:          break;
  }

  return "StructuredValue";
}



// -----------------------------------------------------------------------------
//
// dateTimeUnwrap - an NGSI-LD DateTime, Date or Time value { "@type": "DateTime", "@value": "..." } is the string, in
// NGSIv2, of the type of that name, in *v2TypeP
//
static CorNode* dateTimeUnwrap(CorNode* attrP, CorNode* valueP, const char** v2TypeP)
{
  if ((valueP == NULL) || (valueP->type != CorObject))
    return NULL;

  CorNode* atTypeP  = corTreeLookup(valueP, "@type");
  CorNode* atValueP = corTreeLookup(valueP, "@value");

  if ((atTypeP == NULL) || (atValueP == NULL) || (atTypeP->type != CorString))
    return NULL;

  const char* t = atTypeP->value.s;

  if ((strcmp(t, "DateTime") != 0) && (strcmp(t, "Date") != 0) && (strcmp(t, "Time") != 0))
    return NULL;

  *v2TypeP = t;

  corTreeChildRemove(valueP, atValueP);
  ldNodeRename(atValueP, valueP->name);
  corTreeChildReplace(attrP, valueP, atValueP);

  return atValueP;
}



// -----------------------------------------------------------------------------
//
// metadataItem - an NGSIv2 metadata item { "type": T, "value": V } holding V
//
static CorNode* metadataItem(CorAlloc* allocP, const char* name, const char* type, CorNode* valueP)
{
  CorNode* itemP = corTreeObject(allocP, name);

  ldNodeRename(valueP, (char*) "value");
  corTreeChildAdd(itemP, corTreeString(allocP, "type", type));
  corTreeChildAdd(itemP, valueP);

  return itemP;
}



// -----------------------------------------------------------------------------
//
// metadataAsked - is the metadata (a sub-attribute, observedAt, unitCode) one the request shows?
//
static bool metadataAsked(V2Projection* projP, const char* name)
{
  if (projP->mdAll == true)
    return true;

  for (int ix = 0; (projP->mdV != NULL) && (projP->mdV[ix] != NULL); ix++)   // a zeroed projection: no metadata
  {
    if (strcmp(projP->mdV[ix], name) == 0)
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// dateTimeMillis - a builtin DateTime (the broker's times, an entity's expiresAt) in Orion's form: the fraction exactly
//                  three digits, "2026-12-12T19:33:27.935Z" - cut or padded with zeros. Not an ISO DateTime string: as it is
//
static void dateTimeMillis(CorNode* nodeP, CorAlloc* allocP)
{
  if ((nodeP == NULL) || (nodeP->type != CorString))
    return;

  const char* s   = nodeP->value.s;
  int         len = strlen(s);

  if ((len < 20) || (s[len - 1] != 'Z') || (s[10] != 'T'))
    return;

  const char* dotP  = strchr(s, '.');
  int         whole = (dotP != NULL) ? (int) (dotP - s) : len - 1;   // up to the seconds
  char*       out   = corAlloc(allocP, whole + sizeof(".000Z"));
  int         ix    = whole;

  memcpy(out, s, whole);
  out[ix++] = '.';

  for (int dIx = 0; dIx < 3; dIx++)
  {
    char c = '0';

    if ((dotP != NULL) && (dotP + 1 + dIx < &s[len - 1]))
      c = dotP[1 + dIx];

    out[ix++] = c;
  }

  out[ix++] = 'Z';
  out[ix]   = 0;

  nodeP->value.s = out;
}



// -----------------------------------------------------------------------------
//
// deletionMarkerIs - NGSI-LD's deletion marker as an attribute's value: "urn:ngsi-ld:null", or a LanguageProperty's
// languageMap {"@none": "urn:ngsi-ld:null"} (TS 104-175 clause 10.5.7)
//
static bool deletionMarkerIs(CorNode* valueP)
{
  if ((valueP->type == CorObject) && (valueP->value.head != NULL) && (valueP->value.head->next == NULL) &&
      (valueP->value.head->name != NULL) && (strcmp(valueP->value.head->name, "@none") == 0))
    valueP = valueP->value.head;

  return (valueP->type == CorString) && (strcmp(valueP->value.s, LD_VOCAB_NGSILD_NULL) == 0);
}



// -----------------------------------------------------------------------------
//
// builtinAttr - an NGSIv2 builtin attribute (DateTime) named 'name', from an entity member (createdAt, ...) already
// out of the entity; NULL: not asked for
//
// keyValues: the attribute is its value.
//
static CorNode* builtinAttr(CorNode* memberP, bool asked, const char* name, const char* type, bool keyValues, CorAlloc* allocP)
{
  if (asked == false)
    return NULL;

  if (strcmp(type, "DateTime") == 0)
    dateTimeMillis(memberP, allocP);

  if (keyValues)
  {
    ldNodeRename(memberP, (char*) name);
    return memberP;
  }

  CorNode* attrP = metadataItem(allocP, name, type, memberP);

  corTreeChildAdd(attrP, corTreeObject(allocP, "metadata"));

  return attrP;
}



static CorNode* attrFromLd(CorNode* attrP, bool isMetadata, V2Projection* projP, CorAlloc* allocP);



// -----------------------------------------------------------------------------
//
// previousKeyIs - a member showChanges gives an attribute: its value before the change (previousValue, previousObject,
// previousLanguageMap, ...)
//
static bool previousKeyIs(int termId)
{
  switch (termId)
  {
  case CorTermPreviousValue:
  case CorTermPreviousObject:
  case CorTermPreviousLanguageMap:
  case CorTermPreviousValueList:
  case CorTermPreviousObjectList:
  case CorTermPreviousJson:
  case CorTermPreviousVocab:
  case CorTermPreviousDateTimeValue:
  case CorTermPreviousDateValue:
  case CorTermPreviousTimeValue:
    return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// previousValueMetadata - NGSIv2's metadata previousValue { "type", "value" } from an attribute's previous<X>: the
// value before the change shown as an attribute of the same type (and valueType) with it as its <x> would be
//
static CorNode* previousValueMetadata(CorNode* prevP, const char* ldType, CorNode* valueTypeP, V2Projection* projP, CorAlloc* allocP)
{
  const char* key      = &prevP->name[sizeof("previous") - 1];
  char*       valueKey = (char*) corAlloc(allocP, strlen(key) + 1);

  strcpy(valueKey, key);
  valueKey[0] = tolower((unsigned char) valueKey[0]);

  CorNode* itemP = corTreeObject(allocP, "previousValue");

  corTreeChildAdd(itemP, corTreeString(allocP, "type", ldType));
  if (valueTypeP != NULL)
    corTreeChildAdd(itemP, corTreeClone(allocP, valueTypeP));

  ldNodeRename(prevP, valueKey);
  corTreeChildAdd(itemP, prevP);

  attrFromLd(itemP, true, projP, allocP);

  return itemP;
}



// -----------------------------------------------------------------------------
//
// attrFromLd - one NGSI-LD attribute (an object) made an NGSIv2 attribute (isMetadata: an NGSIv2 metadata), in
// place: { "type", "value", "metadata" }
//
// - type:      the attribute's valueType, when it has one (an NGSIv2 attribute type migrated is a valueType); else
//              v2TypeOf
// - value:     the NGSI-LD value, whatever member held it (value, object, languageMap, valueList, ...)
// - metadata:  the sub-attributes, each made an NGSIv2 metadata the same way, and observedAt (DateTime) and
//              unitCode (Text), which NGSIv2 has no place for but metadata. A metadata has no metadata.
//
// The metadata are those projP asks for: the builtin ones by name only - dateCreated, dateModified (the attribute's
// createdAt and modifiedAt) and, in a notification, previousValue (showChanges' previous<X>), actionType (the
// broker's x-ngsiv2-actionType) and dateDeleted (a deleted attribute's deletedAt) - the others all (mdAll) or by name.
//
// An attribute deleted (in a notification) has the value null: NGSI-LD's deletion marker "urn:ngsi-ld:null" (a
// LanguageProperty's {"@none": "urn:ngsi-ld:null"}) is NGSI-LD's notation, and no value an attribute can hold - its
// actionType "delete" tells it from an attribute set to null.
//
// Returns the node that stands for the attribute in keyValues - its value.
//
static CorNode* attrFromLd(CorNode* attrP, bool isMetadata, V2Projection* projP, CorAlloc* allocP)
{
  CorNode* typeP      = NULL;
  CorNode* valueP     = NULL;
  CorNode* valueTypeP = NULL;

  for (CorNode* memberP = attrP->value.head; memberP != NULL; memberP = memberP->next)
  {
    if      (ldTermId(memberP) == CorTermType)       typeP      = memberP;
    else if (ldTermId(memberP) == CorTermValueType)  valueTypeP = memberP;
    else if (v2LdValueKeyIs(memberP))                    valueP     = memberP;
  }

  if ((valueP != NULL) && (deletionMarkerIs(valueP) == true))
  {
    valueP->type    = CorNull;
    valueP->value.s = NULL;
  }

  const char* ldType  = ((typeP != NULL) && (typeP->type == CorString)) ? typeP->value.s : "Property";
  const char* v2Type  = NULL;
  CorNode*    dtP     = (strcmp(ldType, "Property") == 0) ? dateTimeUnwrap(attrP, valueP, &v2Type) : NULL;

  if (dtP != NULL)
    valueP = dtP;
  else
    v2Type = v2TypeOf(ldType, valueP);

  if ((valueTypeP != NULL) && (valueTypeP->type == CorString))
  {
    v2Type = valueTypeP->value.s;

    //
    // A GeoProperty an NGSIv2 geo:point, geo:line, geo:polygon or geo:box was written as: its value as NGSIv2 has it.
    // The valueType is expanded here, by the core context's @vocab (written through the API) or not (migrated):
    // compacted, it is the NGSIv2 type either way.
    //
    const char* geoType = ((valueP != NULL) && (strcmp(ldType, "GeoProperty") == 0)) ? corLdCompact(corLdCoreContext(), v2Type, allocP) : NULL;

    if ((geoType != NULL) && (strncmp(geoType, "geo:", 4) == 0))
    {
      CorNode* v2ValueP = v2GeoValueFromLd(geoType, valueP, allocP);

      if (v2ValueP != NULL)
      {
        ldNodeRename(v2ValueP, valueP->name);
        corTreeChildReplace(attrP, valueP, v2ValueP);
        valueP = v2ValueP;
      }
    }
  }

  //
  // Everything but type and value leaves the attribute; what NGSIv2 can show goes into its metadata
  //
  CorNode* metadataP = corTreeObject(allocP, "metadata");
  CorNode* memberP   = attrP->value.head;

  while (memberP != NULL)
  {
    CorNode* nextP = memberP->next;

    if ((memberP == typeP) || (memberP == valueP))
    {
      memberP = nextP;
      continue;
    }

    corTreeChildRemove(attrP, memberP);

    int termId = ldTermId(memberP);

    if (isMetadata == false)
    {
      if ((termId == CorTermCreatedAt) && (projP->mdDateCreated == true))
      {
        dateTimeMillis(memberP, allocP);
        corTreeChildAdd(metadataP, metadataItem(allocP, "dateCreated", "DateTime", memberP));
      }
      else if ((termId == CorTermModifiedAt) && (projP->mdDateModified == true))
      {
        dateTimeMillis(memberP, allocP);
        corTreeChildAdd(metadataP, metadataItem(allocP, "dateModified", "DateTime", memberP));
      }
      else if (termId == CorTermDeletedAt)
      {
        if ((projP->mdDateDeleted == true) && (memberP->type == CorString))
        {
          dateTimeMillis(memberP, allocP);
          corTreeChildAdd(metadataP, metadataItem(allocP, "dateDeleted", "DateTime", memberP));
        }
      }
      else if (previousKeyIs(termId))
      {
        if (projP->mdPreviousValue == true)
          corTreeChildAdd(metadataP, previousValueMetadata(memberP, ldType, valueTypeP, projP, allocP));
      }
      else if ((memberP->name != NULL) && (strcmp(memberP->name, "x-ngsiv2-actionType") == 0))
      {
        if (projP->mdActionType == true)
          corTreeChildAdd(metadataP, metadataItem(allocP, "actionType", "Text", memberP));
      }
      else if ((memberP->name != NULL) && (strcmp(memberP->name, "https://uri.fiware.org/ns/v2#unitCode") == 0))
      {
        //
        // NGSIv2's unitCode where NGSI-LD has none (v2UnitCodeToLd): the metadata unitCode
        //
        if ((memberP->type == CorObject) && (metadataAsked(projP, "unitCode") == true))
        {
          attrFromLd(memberP, true, projP, allocP);
          ldNodeRename(memberP, "unitCode");
          corTreeChildAdd(metadataP, memberP);
        }
      }
      else if (metadataAsked(projP, memberP->name) == true)
      {
        if (termId == CorTermObservedAt)
          corTreeChildAdd(metadataP, metadataItem(allocP, memberP->name, "DateTime", memberP));
        else if (termId == CorTermUnitCode)
          corTreeChildAdd(metadataP, metadataItem(allocP, memberP->name, "Text", memberP));
        else if ((memberP->type == CorObject) && (termId != CorTermValueType))
        {
          attrFromLd(memberP, true, projP, allocP);
          corTreeChildAdd(metadataP, memberP);
        }
      }
    }

    memberP = nextP;
  }

  if (typeP == NULL)
  {
    typeP = corTreeString(allocP, "type", v2Type);
    corTreeChildAdd(attrP, typeP);
  }
  else
  {
    typeP->type    = CorString;
    typeP->value.s = (char*) v2Type;
  }

  if (valueP == NULL)
  {
    valueP = corTreeNull(allocP, "value");
    corTreeChildAdd(attrP, valueP);
  }
  else
    ldNodeRename(valueP, (char*) "value");

  if (isMetadata == false)
    corTreeChildAdd(attrP, metadataP);

  return valueP;
}



// -----------------------------------------------------------------------------
//
// instancePick - the instance NGSIv2 shows of a multi-instance attribute: the default instance (no datasetId).
// NGSIv2 has no datasetId - one instance per attribute, the default one. NULL: none, the attribute is not shown.
//
static CorNode* instancePick(CorNode* arrayP)
{
  for (CorNode* instanceP = arrayP->value.head; instanceP != NULL; instanceP = instanceP->next)
  {
    if ((instanceP->type == CorObject) && (corTreeLookup(instanceP, "datasetId") == NULL))
      return instanceP;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// v2EntityFromLd -
//
void v2EntityFromLd(CorNode* entityP, bool keyValues, V2Projection* projP, CorAlloc* allocP)
{
  if ((entityP == NULL) || (entityP->type != CorObject))
    return;

  CorNode* builtinV[6] = { NULL, NULL, NULL, NULL, NULL, NULL };  // dateCreated, dateModified, dateExpires, servicePath,
                                                                    // alterationType, dateDeleted: after the attributes
  CorNode* memberP     = entityP->value.head;

  while (memberP != NULL)
  {
    CorNode* nextP  = memberP->next;
    int      termId = ldTermId(memberP);

    if (termId == CorTermId)
    {
      memberP = nextP;
      continue;
    }

    if (termId == CorTermType)
    {
      //
      // An NGSIv2 entity has one type: the first of several
      //
      if ((memberP->type == CorArray) && (memberP->value.head != NULL))
      {
        memberP->type    = CorString;
        memberP->value.s = memberP->value.head->value.s;
      }

      memberP = nextP;
      continue;
    }

    //
    // The builtin attributes: the entity's createdAt, modifiedAt and expiresAt, when attrs names them
    //
    if ((termId == CorTermCreatedAt) || (termId == CorTermModifiedAt) || (termId == CorTermExpiresAt))
    {
      corTreeChildRemove(entityP, memberP);

      if (termId == CorTermCreatedAt)
        builtinV[0] = builtinAttr(memberP, projP->dateCreated, "dateCreated", "DateTime", keyValues, allocP);
      else if (termId == CorTermModifiedAt)
        builtinV[1] = builtinAttr(memberP, projP->dateModified, "dateModified", "DateTime", keyValues, allocP);
      else
        builtinV[2] = builtinAttr(memberP, projP->dateExpires, "dateExpires", "DateTime", keyValues, allocP);

      memberP = nextP;
      continue;
    }

    //
    // The builtin attributes servicePath (the Scope, the first of several) and, in a notification, alterationType
    //
    if ((termId == CorTermScope) && (projP->servicePath == true))
    {
      CorNode* pathP = ((memberP->type == CorArray) && (memberP->value.head != NULL)) ? memberP->value.head : memberP;

      if (pathP->type == CorString)
        builtinV[3] = builtinAttr(corTreeString(allocP, NULL, pathP->value.s), true, "servicePath", "Text", keyValues, allocP);
    }

    //
    // In a notification of an entity deleted: the deletion's time (the broker's deletedAt), the builtin dateDeleted
    //
    if (termId == CorTermDeletedAt)
    {
      corTreeChildRemove(entityP, memberP);
      if (memberP->type == CorString)
        builtinV[5] = builtinAttr(memberP, projP->dateDeleted, "dateDeleted", "DateTime", keyValues, allocP);
      memberP = nextP;
      continue;
    }

    if ((memberP->name != NULL) && (strcmp(memberP->name, "x-ngsiv2-alterationType") == 0))
    {
      corTreeChildRemove(entityP, memberP);
      builtinV[4] = builtinAttr(memberP, projP->alterationType, "alterationType", "Text", keyValues, allocP);
      memberP = nextP;
      continue;
    }

    //
    // Not an attribute: scope, @context, ...
    //
    if ((memberP->name[0] == '@') || (termId == CorTermScope) || ((memberP->type != CorObject) && (memberP->type != CorArray)))
    {
      corTreeChildRemove(entityP, memberP);
      memberP = nextP;
      continue;
    }

    CorNode* attrP = memberP;

    //
    // One instance, with a datasetId: not the default instance - NGSIv2 does not show it
    //
    if ((memberP->type == CorObject) && (corTreeLookup(memberP, "datasetId") != NULL))
    {
      corTreeChildRemove(entityP, memberP);
      memberP = nextP;
      continue;
    }

    if (memberP->type == CorArray)
    {
      attrP = instancePick(memberP);

      if ((attrP == NULL) || (attrP->type != CorObject))
      {
        corTreeChildRemove(entityP, memberP);
        memberP = nextP;
        continue;
      }

      corTreeChildRemove(memberP, attrP);
      ldNodeRename(attrP, memberP->name);
      corTreeChildReplace(entityP, memberP, attrP);
    }

    CorNode* valueP = attrFromLd(attrP, false, projP, allocP);

    if (keyValues)
    {
      corTreeChildRemove(attrP, valueP);
      ldNodeRename(valueP, attrP->name);
      corTreeChildReplace(entityP, attrP, valueP);
    }

    memberP = nextP;
  }

  if ((projP->servicePath == true) && (builtinV[3] == NULL))   // no Scope: the root
    builtinV[3] = builtinAttr(corTreeString(allocP, NULL, "/"), true, "servicePath", "Text", keyValues, allocP);

  for (int ix = 0; ix < 6; ix++)
  {
    if (builtinV[ix] != NULL)
      corTreeChildAdd(entityP, builtinV[ix]);
  }
}
