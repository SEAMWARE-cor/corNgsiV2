//
// FILE            v2Values.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL

#include "corAlloc/CorAlloc.h"                          // CorAlloc
#include "corTree/CorNode.h"                            // CorNode, CorArray
#include "corTree/corTreeBuilder.h"                     // corTreeArray, corTreeNull, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeChildReplace.h"                // corTreeChildReplace
#include "corTree/corTreeEqual.h"                       // corTreeEqual
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corJsonld/corLdCompactTree.h"                 // corLdCompactTreeWith
#include "corJsonld/corLdInit.h"                        // corLdCoreContext
#include "corNgsild/CorTerm.h"                          // CorTermId, CorTermType
#include "corNgsild/ldTermId.h"                         // ldTermId, ldNodeRename

#include "v2Values.h"                                   // Own interface



// -----------------------------------------------------------------------------
//
// valueRepeated - is a value equal to one already in the array?
//
static bool valueRepeated(CorNode* arrayP, CorNode* valueP)
{
  for (CorNode* itemP = arrayP->value.head; itemP != NULL; itemP = itemP->next)
  {
    if (corTreeEqual(itemP, valueP))
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// v2ValuesOf - an entity in keyValues (v2EntityFromLd) as NGSIv2's values: the array of its attribute values
//
// In the order of attrsV (the URL parameter attrs, as the entity's names still are here - v2AttrsList): an
// attribute of attrs that the entity has not is null in its place, so each position is one attribute. Without attrs,
// the entity's attributes as they come. id and type are not attributes and are left out.
// unique: a value equal to one already in the array is left out.
//
CorNode* v2ValuesOf(CorNode* entityP, char** attrsV, bool unique, CorAlloc* allocP)
{
  CorNode* arrayP = corTreeArray(allocP, entityP->name);

  if (attrsV != NULL)
  {
    for (int ix = 0; attrsV[ix] != NULL; ix++)
    {
      CorNode* valueP = corTreeLookup(entityP, attrsV[ix]);

      if (valueP != NULL)
        corTreeChildRemove(entityP, valueP);
      else
        valueP = corTreeNull(allocP, NULL);

      ldNodeRename(valueP, (char*) "");

      if ((unique == false) || (valueRepeated(arrayP, valueP) == false))
        corTreeChildAdd(arrayP, valueP);
    }

    return arrayP;
  }

  CorNode* memberP = entityP->value.head;

  while (memberP != NULL)
  {
    CorNode* nextP  = memberP->next;
    int      termId = ldTermId(memberP);

    if ((termId != CorTermId) && (termId != CorTermType) && ((unique == false) || (valueRepeated(arrayP, memberP) == false)))
    {
      corTreeChildRemove(entityP, memberP);
      ldNodeRename(memberP, (char*) "");
      corTreeChildAdd(arrayP, memberP);
    }

    memberP = nextP;
  }

  return arrayP;
}



// -----------------------------------------------------------------------------
//
// v2ValuesRows - an array of entities in keyValues as NGSIv2's values: an array of their values arrays
//
// unique: an entity whose values array is equal to an earlier one's is left out - each row once.
//
void v2ValuesRows(CorNode* arrayP, char** attrsV, bool unique, CorAlloc* allocP)
{
  CorNode* entityP = arrayP->value.head;

  while (entityP != NULL)
  {
    CorNode* nextP = entityP->next;
    CorNode* rowP  = v2ValuesOf(entityP, attrsV, false, allocP);
    bool     again = false;

    if (unique)
    {
      for (CorNode* earlierP = arrayP->value.head; earlierP != entityP; earlierP = earlierP->next)
      {
        if (corTreeEqual(earlierP, rowP))
        {
          again = true;
          break;
        }
      }
    }

    if (again)
      corTreeChildRemove(arrayP, entityP);
    else
      corTreeChildReplace(arrayP, entityP, rowP);

    entityP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// v2ValuesCompact -
//
void v2ValuesCompact(CorNode* arrayP, CorLdContext* contextP, CorAlloc* allocP)
{
  for (CorNode* itemP = arrayP->value.head; itemP != NULL; itemP = itemP->next)
  {
    if (itemP->type == CorObject)
      corLdCompactTreeWith(itemP, (contextP != NULL) ? contextP : corLdCoreContext(), allocP);
    else if (itemP->type == CorArray)
      v2ValuesCompact(itemP, contextP, allocP);
  }
}
