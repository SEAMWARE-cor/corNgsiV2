#ifndef V2_ENTITY_FROM_LD_H_
#define V2_ENTITY_FROM_LD_H_

//
// FILE            v2EntityFromLd.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool

#include "corAlloc/CorAlloc.h"                          // CorAlloc
#include "corTree/CorNode.h"                            // CorNode

#include "v2Builtins.h"                                 // V2Projection



// -----------------------------------------------------------------------------
//
// v2EntityFromLd - an NGSI-LD entity (API form, normalized, names expanded) made an NGSIv2 entity, in place
//
// keyValues: each attribute is its value (NGSIv2 options=keyValues).
// projP:     the builtin attributes and metadata asked for, and which metadata are shown (v2Builtins.h).
//
extern void v2EntityFromLd(CorNode* entityP, bool keyValues, V2Projection* projP, CorAlloc* allocP);



// -----------------------------------------------------------------------------
//
// v2TypeOf - the NGSIv2 attribute type of an NGSI-LD attribute of type ldType that has no valueType, by its value
//            member valueP (value, object, json, dateTimeValue, ...; NULL: none): a Property and a JsonProperty by
//            their JSON (Number, Text, Boolean, StructuredValue, None), a GeoProperty geo:json, a TemporalProperty by
//            its key (DateTime, Date, Time); any other attribute type is its own name
//
extern const char* v2TypeOf(const char* ldType, CorNode* valueP);



// -----------------------------------------------------------------------------
//
// v2LdValueKeyIs - is this the member that holds an NGSI-LD attribute's value (value, object, json, dateTimeValue, ...)?
//
extern bool v2LdValueKeyIs(CorNode* nodeP);

#endif  // V2_ENTITY_FROM_LD_H_
