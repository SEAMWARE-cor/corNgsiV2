#ifndef V2_BUILTINS_H_
#define V2_BUILTINS_H_

//
// FILE            v2Builtins.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool

#include "corAlloc/CorAlloc.h"                          // CorAlloc



// -----------------------------------------------------------------------------
//
// V2Projection - what an NGSIv2 read shows of an entity, beyond its attributes: from the URL parameters attrs and
// metadata
//
// NGSIv2's builtin attributes (dateCreated, dateModified, dateExpires, servicePath; in a notification also alterationType) and builtin metadata (dateCreated,
// dateModified; in a notification also previousValue and actionType) are shown only when asked for by name. Without the parameter metadata, or with '*' in it, every
// metadata of the attribute is shown (mdAll); else only those of mdV.
//
typedef struct V2Projection
{
  bool   dateCreated;      // the builtin attributes: the entity's createdAt, modifiedAt, expiresAt
  bool   dateModified;
  bool   dateExpires;
  bool   servicePath;      // the builtin attribute servicePath: the entity's Scope ("/" with none)
  bool   alterationType;   // notifications only: the kind of change (x-ngsiv2-alterationType, from the broker)
  bool   dateDeleted;      // notifications only: an entity deleted - the deletion's time (its deletedAt, from the broker)
  bool   mdDateCreated;    // the builtin metadata: the attribute's createdAt, modifiedAt
  bool   mdDateModified;
  bool   mdDateDeleted;    // notifications only: an attribute deleted - the deletion's time (its deletedAt)
  bool   mdPreviousValue;  // notifications only: the attribute's value before the change (showChanges' previous<X>)
  bool   mdActionType;     // notifications only: how the change wrote the attribute (x-ngsiv2-actionType, from the broker)
  bool   mdAll;            // every metadata of an attribute (no metadata parameter, or '*' in it)
  char** mdV;              // else these, each name as sent and expanded with the request's @context; NULL-terminated
} V2Projection;



// -----------------------------------------------------------------------------
//
// v2AttrsHook - NGSIv2's attrs (from the param hook): a projection, NGSI-LD's pick
//
extern void v2AttrsHook(const char* value);



// -----------------------------------------------------------------------------
//
// v2MetadataHook - NGSIv2's metadata (from the param hook): a builtin metadata needs the broker's sysAttrs
//
extern void v2MetadataHook(const char* value);



// -----------------------------------------------------------------------------
//
// v2ProjectionGet - the request's V2Projection
//
extern void v2ProjectionGet(V2Projection* projP, CorAlloc* allocP);



// -----------------------------------------------------------------------------
//
// v2AttrsList - the attributes of attrs, in its order, as an entity's member names are when v2Values.c reads them
//
extern char** v2AttrsList(CorAlloc* allocP);

#endif  // V2_BUILTINS_H_
