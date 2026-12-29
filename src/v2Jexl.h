#ifndef SRC_V2_JEXL_H_
#define SRC_V2_JEXL_H_

//
// FILE            v2Jexl.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool

#include "corAlloc/CorAlloc.h"                           // CorAlloc
#include "corTree/CorNode.h"                             // CorNode



// -----------------------------------------------------------------------------
//
// V2JexlLookup - the context: the value of an identifier, NULL if it has none (undefined). The value is not changed
//
typedef CorNode* (*V2JexlLookup)(void* lookupCtx, const char* name);



// -----------------------------------------------------------------------------
//
// v2JexlEval - the value of a JEXL expression (the text of a ${...} macro, len bytes) in a context
//
// NULL: the expression is an identifier the context has not (undefined). A null node: the expression failed - a syntax
// error, an unknown transformation, an operation on an undefined identifier or on values it does not take. Else the
// value - a node of the context's, or one made in allocP: never changed, cloned before it is put in a tree.
//
extern CorNode* v2JexlEval(const char* expr, int len, V2JexlLookup lookup, void* lookupCtx, CorAlloc* allocP);



// -----------------------------------------------------------------------------
//
// v2DeeperThan - has the value more than levels arrays and objects inside each other?
//
extern bool v2DeeperThan(CorNode* valueP, int levels);

#endif  // SRC_V2_JEXL_H_
