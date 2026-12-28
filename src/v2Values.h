#ifndef V2_VALUES_H_
#define V2_VALUES_H_

//
// FILE            v2Values.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool

#include "corAlloc/CorAlloc.h"                          // CorAlloc
#include "corTree/CorNode.h"                            // CorNode
#include "corJsonld/CorLdContext.h"                     // CorLdContext



extern CorNode* v2ValuesOf(CorNode* entityP, char** attrsV, bool unique, CorAlloc* allocP);
extern void     v2ValuesRows(CorNode* arrayP, char** attrsV, bool unique, CorAlloc* allocP);



// -----------------------------------------------------------------------------
//
// v2ValuesCompact - the names inside the values of an array (v2ValuesOf) or of its rows (v2ValuesRows) made short: the
//                   broker compacts the members of entities, and here there are none
//
extern void v2ValuesCompact(CorNode* arrayP, CorLdContext* contextP, CorAlloc* allocP);

#endif  // V2_VALUES_H_
