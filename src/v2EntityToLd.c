//
// FILE            v2EntityToLd.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <string.h>                                     // strcmp, strncmp, strpbrk

#include "corAlloc/CorAlloc.h"                          // CorAlloc
#include "corTree/CorNode.h"                            // CorNode, Cor*
#include "corTree/corTreeBuilder.h"                     // corTreeObject, corTreeString, corTreeNull, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeChildReplace.h"                // corTreeChildReplace
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corNgsild/ldError.h"                          // ldError
#include "corNgsild/ldNameContentCheck.h"               // ldIsValidName
#include "corNgsild/LdProblem.h"                        // LD_ERROR_*
#include "corNgsild/ldCheckUri.h"                       // ldUriValid
#include "corNgsild/ldTermId.h"                         // ldNodeRename

#include "v2Geo.h"                                      // v2GeoValueToLd
#include "v2EntityFromLd.h"                             // v2TypeOf
#include "v2EntityToLd.h"                               // Own interface



// -----------------------------------------------------------------------------
//
// v2DefaultType - the NGSIv2 type of an attribute or metadata written with none: by its value
//
static const char* v2DefaultType(CorNode* valueP)
{
  switch (valueP->type)
  {
  case CorString:   return "Text";
  case CorInt:
  case CorFloat:    return "Number";
  case CorBoolean:  return "Boolean";
  case CorNull:     return "None";
  default:          return "StructuredValue";
  }
}



// -----------------------------------------------------------------------------
//
// hasEmptyArray - NGSI-LD takes no empty array as a value, anywhere inside it, but in a JsonProperty's json
//
static bool hasEmptyArray(CorNode* nodeP)
{
  if ((nodeP->type != CorArray) && (nodeP->type != CorObject))
    return false;

  if ((nodeP->type == CorArray) && (nodeP->value.head == NULL))
    return true;

  for (CorNode* childP = nodeP->value.head; childP != NULL; childP = childP->next)
  {
    if (hasEmptyArray(childP) == true)
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// uriListIs - is the value a non-empty array of URIs (a ListRelationship's objectList)?
//
static bool uriListIs(CorNode* valueP)
{
  if ((valueP->type != CorArray) || (valueP->value.head == NULL))
    return false;

  for (CorNode* itemP = valueP->value.head; itemP != NULL; itemP = itemP->next)
  {
    if ((itemP->type != CorString) || (ldUriValid(itemP->value.s) == false))
      return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// reservedIs - is the name one in the list (NULL-terminated)?
//
static bool reservedIs(const char* name, const char** listV)
{
  for (int ix = 0; listV[ix] != NULL; ix++)
  {
    if (strcmp(name, listV[ix]) == 0)
      return true;
  }

  return false;
}

//
// Names no attribute, no metadata of a write may have: NGSIv2's builtin ones, and NGSI-LD's own members of an entity, of an
// attribute - its scope and its times (an attribute createdAt would be dropped, the write a success)
//
static const char* reservedAttrNameV[]     = { "dateCreated", "dateModified", "geo:distance", "*",
                                               "scope", "createdAt", "modifiedAt", "deletedAt", "expiresAt", NULL };
static const char* reservedMetadataNameV[] = { "dateCreated", "dateModified", "previousValue", "actionType", "*",
                                               "createdAt", "modifiedAt", "deletedAt", NULL };



// -----------------------------------------------------------------------------
//
// ldAttrMake - an NGSI-LD attribute named 'name' from an NGSIv2 attribute (or metadata: isMetadata) of type v2Type
// with the value valueP (detached from where it came)
//
// Exactly as the migration converts the NGSIv2 attributes of a deployment (tools/migrate/orionExport.py), so a
// written entity and a migrated one are the same:
//
//   Relationship   a URI: a Relationship; an array of URIs: a ListRelationship; any other value: a Property
//                  (an attribute only - a metadata is never a Relationship, as in the migration)
//   geo:point, geo:line, geo:polygon, geo:box, geo:json
//                  a GeoProperty, its value GeoJSON
//   DateTime       a TemporalProperty, its value dateTimeValue (null: a JsonProperty)
//   any value null, or with an empty array inside, or an array of one
//                  a JsonProperty: NGSI-LD has no Property for them (an array of one is its element, in JSON-LD)
//   the rest       a Property
//
// An NGSIv2 type the NGSI-LD attribute does not give back by itself (v2TypeOf) is its valueType - a migrated or
// written NGSIv2 attribute reads back as it was written.
//
// NULL: the value is not one of its type's - the 400 is set.
//
static CorNode* ldAttrMake(const char* name, const char* v2Type, CorNode* valueP, bool isMetadata, CorAlloc* allocP)
{
  const char* ldType;
  const char* valueKey;

  if ((isMetadata == false) && (strcmp(v2Type, "Relationship") == 0) && (valueP->type == CorString) && (ldUriValid(valueP->value.s) == true))
  {
    ldType   = "Relationship";
    valueKey = "object";
  }
  else if ((isMetadata == false) && (strcmp(v2Type, "Relationship") == 0) && (uriListIs(valueP) == true))
  {
    ldType   = "ListRelationship";
    valueKey = "objectList";
  }
  else if (strncmp(v2Type, "geo:", 4) == 0)
  {
    if (strcmp(v2Type, "geo:json") != 0)
    {
      CorNode* geoP = v2GeoValueToLd(v2Type, valueP, allocP);

      if (geoP == NULL)
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "'%s': not a value of type %s ('lat, lon' strings, latitude -90..90, longitude -180..180)", name, v2Type);
        return NULL;
      }

      valueP = geoP;
    }

    ldType   = "GeoProperty";
    valueKey = "value";
  }
  else if ((strcmp(v2Type, "DateTime") == 0) && (valueP->type != CorNull))
  {
    ldType   = "TemporalProperty";
    valueKey = "dateTimeValue";
  }
  else if ((valueP->type == CorNull) || (hasEmptyArray(valueP) == true) || ((valueP->type == CorArray) && (valueP->value.head->next == NULL)))
  {
    ldType   = "JsonProperty";
    valueKey = "json";
  }
  else
  {
    ldType   = "Property";
    valueKey = "value";
  }

  CorNode* attrP = corTreeObject(allocP, name);

  ldNodeRename(valueP, valueKey);
  corTreeChildAdd(attrP, corTreeString(allocP, "type", ldType));
  corTreeChildAdd(attrP, valueP);

  if (strcmp(v2TypeOf(ldType, valueP), v2Type) != 0)
    corTreeChildAdd(attrP, corTreeString(allocP, "valueType", v2Type));

  return attrP;
}



// -----------------------------------------------------------------------------
//
// v2NameValid - a name an NGSIv2 write may give (entity type, attribute, metadata): 1. a URI (a long name), whatever its
//             characters; 2. else a short name - a letter, then letters, digits or '_' (TS 104 175 5.2.2.3), no '.' and
//             no '-' (in NGSIv2's q a '.' is a path; the migration renames such names, orionExport.py validName);
//             3. else invalid.
//
bool v2NameValid(const char* name)
{
  if (ldUriValid(name) == true)
    return true;

  return (ldIsValidName(name) == true) && (strpbrk(name, ".-:") == NULL);
}



// -----------------------------------------------------------------------------
//
// v2UnitCodeToLd -
//
bool v2UnitCodeToLd(CorNode* attrP, const char* v2Type, CorNode* valueP, CorAlloc* allocP)
{
  CorNode*    typeP  = corTreeLookup(attrP, "type");
  const char* ldType = ((typeP != NULL) && (typeP->type == CorString)) ? typeP->value.s : "Property";

  if ((valueP->type == CorString) && ((strcmp(ldType, "Property") == 0) || (strcmp(ldType, "ListProperty") == 0)))
  {
    ldNodeRename(valueP, "unitCode");
    corTreeChildAdd(attrP, valueP);
    return true;
  }

  CorNode* subAttrP = ldAttrMake("https://uri.fiware.org/ns/v2#unitCode", v2Type, valueP, true, allocP);

  if (subAttrP == NULL)
    return false;

  corTreeChildAdd(attrP, subAttrP);
  return true;
}



// -----------------------------------------------------------------------------
//
// metadataToLd - an NGSIv2 attribute's metadata as the sub-attributes of the NGSI-LD attribute attrP
//
// unitCode as v2UnitCodeToLd puts it, observedAt (a string) NGSI-LD's observedAt - as NGSIv2 shows them
// (v2EntityFromLd.c); every other metadata a sub-attribute, made as an attribute is (ldAttrMake).
//
static bool metadataToLd(CorNode* attrP, CorNode* metadataP, CorAlloc* allocP)
{
  if (metadataP->type != CorObject)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "'%s': metadata must be a JSON object", attrP->name);
    return false;
  }

  CorNode* mdP = metadataP->value.head;

  while (mdP != NULL)
  {
    CorNode* nextP = mdP->next;

    if (reservedIs(mdP->name, reservedMetadataNameV) == true)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "'%s': metadata name '%s' is reserved", attrP->name, mdP->name);
      return false;
    }

    if (v2NameValid(mdP->name) == false)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "'%s': metadata name '%s': not an NGSI-LD name - a letter, then letters, digits or '_' (TS 104 175 5.2.2.3), or an IRI", attrP->name, mdP->name);
      return false;
    }

    if (mdP->type != CorObject)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "'%s': metadata '%s' must be a JSON object", attrP->name, mdP->name);
      return false;
    }

    CorNode*    typeP  = NULL;
    CorNode*    valueP = NULL;

    for (CorNode* memberP = mdP->value.head; memberP != NULL; memberP = memberP->next)
    {
      if      (strcmp(memberP->name, "type")  == 0)  typeP  = memberP;
      else if (strcmp(memberP->name, "value") == 0)  valueP = memberP;
      else
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "'%s': metadata '%s': unrecognized property '%s'", attrP->name, mdP->name, memberP->name);
        return false;
      }
    }

    if ((typeP != NULL) && ((typeP->type != CorString) || (typeP->value.s[0] == 0)))
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "'%s': metadata '%s': its type must be a non-empty string", attrP->name, mdP->name);
      return false;
    }

    if (valueP == NULL)
      valueP = corTreeNull(allocP, "value");
    else
      corTreeChildRemove(mdP, valueP);

    corTreeChildRemove(metadataP, mdP);

    const char* v2Type = (typeP != NULL) ? typeP->value.s : v2DefaultType(valueP);

    if (strcmp(mdP->name, "unitCode") == 0)
    {
      if (v2UnitCodeToLd(attrP, v2Type, valueP, allocP) == false)
        return false;
    }
    else if ((strcmp(mdP->name, "observedAt") == 0) && (valueP->type == CorString))
    {
      ldNodeRename(valueP, mdP->name);
      corTreeChildAdd(attrP, valueP);
    }
    else
    {
      CorNode* subAttrP = ldAttrMake(mdP->name, v2Type, valueP, true, allocP);

      if (subAttrP == NULL)
        return false;

      corTreeChildAdd(attrP, subAttrP);
    }

    mdP = nextP;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// v2AttrToLd -
//
CorNode* v2AttrToLd(CorNode* v2AttrP, bool keyValues, CorAlloc* allocP)
{
  const char* name = v2AttrP->name;

  if (reservedIs(name, reservedAttrNameV) == true)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "attribute name '%s' is reserved", name);
    return NULL;
  }

  if (v2NameValid(name) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "attribute name '%s': not an NGSI-LD name - a letter, then letters, digits or '_' (TS 104 175 5.2.2.3), or an IRI", name);
    return NULL;
  }

  if (keyValues == true)
    return ldAttrMake(name, v2DefaultType(v2AttrP), v2AttrP, false, allocP);

  if (v2AttrP->type != CorObject)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "attribute '%s' must be a JSON object, unless keyValues option is used", name);
    return NULL;
  }

  CorNode* typeP     = NULL;
  CorNode* valueP    = NULL;
  CorNode* metadataP = NULL;

  for (CorNode* memberP = v2AttrP->value.head; memberP != NULL; memberP = memberP->next)
  {
    if      (strcmp(memberP->name, "type")     == 0)  typeP     = memberP;
    else if (strcmp(memberP->name, "value")    == 0)  valueP    = memberP;
    else if (strcmp(memberP->name, "metadata") == 0)  metadataP = memberP;
    else
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "attribute '%s': unrecognized property '%s'", name, memberP->name);
      return NULL;
    }
  }

  if ((typeP != NULL) && ((typeP->type != CorString) || (typeP->value.s[0] == 0)))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "attribute '%s': its type must be a non-empty string", name);
    return NULL;
  }

  if (valueP == NULL)
    valueP = corTreeNull(allocP, "value");
  else
    corTreeChildRemove(v2AttrP, valueP);

  const char* v2Type = (typeP != NULL) ? typeP->value.s : v2DefaultType(valueP);
  CorNode*    attrP  = ldAttrMake(name, v2Type, valueP, false, allocP);

  if ((attrP != NULL) && (metadataP != NULL) && (metadataToLd(attrP, metadataP, allocP) == false))
    return NULL;

  return attrP;
}



// -----------------------------------------------------------------------------
//
// membersToLd - the members of an NGSIv2 entity (isEntity) or of a set of its attributes (an update's), made NGSI-LD's
// in place: each attribute v2AttrToLd'd, dateExpires the entity's expiresAt. The entity's id and type are given back in
// *idPP and *typePP; an update has neither.
//
static bool membersToLd(CorNode* containerP, bool keyValues, bool isEntity, CorNode** idPP, CorNode** typePP, CorAlloc* allocP)
{
  CorNode* attrP = containerP->value.head;

  while (attrP != NULL)
  {
    CorNode* nextP = attrP->next;

    if ((strcmp(attrP->name, "id") == 0) || (strcmp(attrP->name, "type") == 0))
    {
      if (isEntity == false)
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "'%s' is not allowed in an update: an entity's id and type do not change", attrP->name);
        return false;
      }

      if (attrP->name[0] == 'i')
        *idPP = attrP;
      else
        *typePP = attrP;
    }
    else if (strcmp(attrP->name, "dateExpires") == 0)
    {
      //
      // The builtin attribute dateExpires: the entity's expiresAt
      //
      CorNode* valueP = (keyValues == true) ? attrP : corTreeLookup(attrP, "value");

      if ((valueP == NULL) || (valueP->type != CorString))
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "dateExpires must be a DateTime string");
        return false;
      }

      if (valueP != attrP)
      {
        corTreeChildRemove(attrP, valueP);
        corTreeChildReplace(containerP, attrP, valueP);
      }

      ldNodeRename(valueP, "expiresAt");
    }
    else
    {
      //
      // keyValues: the attribute is its value, and the value goes into the NGSI-LD attribute - out of the container first
      //
      CorNode* holeP = attrP;

      if (keyValues == true)
      {
        holeP = corTreeNull(allocP, NULL);
        corTreeChildReplace(containerP, attrP, holeP);
      }

      CorNode* ldAttrP = v2AttrToLd(attrP, keyValues, allocP);

      if (ldAttrP == NULL)
        return false;

      corTreeChildReplace(containerP, holeP, ldAttrP);
    }

    attrP = nextP;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// v2AttrsToLd -
//
bool v2AttrsToLd(CorNode* attrsP, bool keyValues, CorAlloc* allocP)
{
  if ((attrsP == NULL) || (attrsP->type != CorObject))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "the attributes must be a JSON object");
    return false;
  }

  return membersToLd(attrsP, keyValues, false, NULL, NULL, allocP);
}



// -----------------------------------------------------------------------------
//
// v2EntityToLd -
//
bool v2EntityToLd(CorNode* entityP, bool keyValues, CorAlloc* allocP)
{
  if ((entityP == NULL) || (entityP->type != CorObject))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "the entity must be a JSON object");
    return false;
  }

  CorNode* idP   = NULL;
  CorNode* typeP = NULL;

  if (membersToLd(entityP, keyValues, true, &idP, &typeP, allocP) == false)
    return false;

  if ((idP == NULL) || (idP->type != CorString) || (idP->value.s[0] == 0))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "entity id: a non-empty string is mandatory");
    return false;
  }

  if (typeP == NULL)
  {
    typeP       = corTreeString(allocP, "type", "Thing");   // after the id, where a client would have written it
    typeP->next = idP->next;
    idP->next   = typeP;

    if (entityP->value.tail == idP)
      entityP->value.tail = typeP;
  }
  else if ((typeP->type != CorString) || (typeP->value.s[0] == 0))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "entity type must be a non-empty string");
    return false;
  }
  else if (v2NameValid(typeP->value.s) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "entity type '%s': not an NGSI-LD name - a letter, then letters, digits or '_' (TS 104 175 5.2.2.3), or an IRI", typeP->value.s);
    return false;
  }

  return true;
}
