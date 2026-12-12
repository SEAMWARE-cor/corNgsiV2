#ifndef V2_ENTITY_TO_LD_H_
#define V2_ENTITY_TO_LD_H_

//
// FILE            v2EntityToLd.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool

#include "corAlloc/CorAlloc.h"                          // CorAlloc
#include "corTree/CorNode.h"                            // CorNode



// -----------------------------------------------------------------------------
//
// v2AttrToLd - an NGSIv2 attribute (its name the node's) as the NGSI-LD attribute it is stored as - the reverse of
//              v2EntityFromLd, and the same conversion as the migration's (tools/migrate/orionExport.py in coraine)
//
// keyValues: the node is the attribute's value, its type the one NGSIv2 gives a value (Text, Number, ...); it becomes
// part of the attribute returned, so it must be out of any container's list.
//
// NULL: not a valid NGSIv2 attribute - the 400 is set.
//
extern CorNode* v2AttrToLd(CorNode* v2AttrP, bool keyValues, CorAlloc* allocP);



// -----------------------------------------------------------------------------
//
// v2UnitCodeToLd - NGSIv2's metadata unitCode (its type v2Type, its value valueP - out of any list) into the NGSI-LD
//                  attribute attrP: a string on a Property or a ListProperty is NGSI-LD's unitCode; any other (an
//                  attribute type NGSI-LD gives no unitCode, or a value no string) the sub-attribute
//                  https://uri.fiware.org/ns/v2#unitCode, shown as the metadata unitCode again (v2EntityFromLd).
//                  false: the 400 is set
//
extern bool v2UnitCodeToLd(CorNode* attrP, const char* v2Type, CorNode* valueP, CorAlloc* allocP);



// -----------------------------------------------------------------------------
//
// v2NameValid - a name an NGSIv2 write may give (entity type, attribute, metadata): 1. a URI (a long name), whatever
//               its characters; 2. else a short name - a letter, then letters, digits or '_'; 3. else invalid
//
extern bool v2NameValid(const char* name);



// -----------------------------------------------------------------------------
//
// v2AttrsToLd - the attributes of an update (an object, its members the attributes - no id, no type) made NGSI-LD's,
//               in place, as v2EntityToLd makes an entity's. false: the 400 is set
//
extern bool v2AttrsToLd(CorNode* attrsP, bool keyValues, CorAlloc* allocP);



// -----------------------------------------------------------------------------
//
// v2EntityToLd - an NGSIv2 entity made the NGSI-LD entity it is stored as, in place: every attribute v2AttrToLd'd,
//                dateExpires the entity's expiresAt, type Thing when it has none (NGSIv2's default)
//
// The names are left as they are: the caller expands them, with the broker's default user @context.
// false: not a valid NGSIv2 entity - the 400 is set.
//
extern bool v2EntityToLd(CorNode* entityP, bool keyValues, CorAlloc* allocP);

#endif  // V2_ENTITY_TO_LD_H_
