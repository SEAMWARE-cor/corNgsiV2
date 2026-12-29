//
// FILE            v2Jexl.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// JEXL (https://github.com/TomFrost/Jexl) - the expressions of NGSIv2's custom notification macros, ${<expression>},
// with Orion's transformations. Evaluated as parsed (no tree is built): a recursive descent over the text, the values
// CorNodes.
//
//   literals         numbers (12, 1.5), strings ('a', "a" - \' \" \\ escapes; any other \x kept as it is), true,
//                    false, null, arrays [a, b], objects { a: 1, "b c": 2 }
//   identifiers      the context's members; a.b, a['b'], a[0] (an array's item, a string's character)
//   unary            ! (not), - (minus)
//   binary           ^ (power); * / // (floor division) %; + -; == != < <= > >= in; && || - JEXL's precedence, && and
//                    || on one level, left to right; + of a string concatenates; && and || give an operand, as in JS
//   ternary          a ? b : c
//   transformations  value|name, value|name(arg, ...) - bind tighter than any operator
//
// The context is a lookup function: the identifiers of a notification's macros are the entity's attributes, its id,
// type, service, servicePath - nothing is copied for an evaluation.
//
// Failsafe, as Orion's: a syntax error, an unknown transformation, an operation on an undefined identifier (but ||, &&,
// ?: and != take it: undefined is falsy, and != null is false) - the expression's value is null.
//
#define _DEFAULT_SOURCE                                  // gmtime_r, timegm under a strict -std=c17
#include <stdbool.h>                                     // bool
#include <limits.h>                                      // INT_MAX
#include <stddef.h>                                      // NULL
#include <stdio.h>                                       // snprintf
#include <stdlib.h>                                      // strtod, strtoll, qsort
#include <string.h>                                      // strlen, strncmp, memcpy, strstr, strchr
#include <math.h>                                        // floor, ceil, pow, fmod, log, log10, log2, sqrt, isfinite
#include <time.h>                                        // time, gmtime_r, timegm
#include <regex.h>                                       // regcomp, regexec, regfree

#include "corAlloc/CorAlloc.h"                           // CorAlloc
#include "corAlloc/corAlloc.h"                           // corAlloc
#include "corAlloc/corAllocStrdup.h"                     // corAllocStrdup
#include "corTree/CorNode.h"                             // CorNode
#include "corTree/corTreeBuilder.h"                      // corTreeObject, corTreeArray, corTreeString, corTreeInteger, ...
#include "corTree/corTreeLookup.h"                       // corTreeLookup
#include "corTree/corTreeClone.h"                        // corTreeClone
#include "corJson/CorJson.h"                             // CorJson
#include "corJson/corJsonCreate.h"                       // corJsonCreate
#include "corJson/corJsonParse.h"                        // corJsonParse
#include "corJson/corJsonRender.h"                       // corJsonFastRender
#include "corJson/corJsonRenderSize.h"                   // corJsonFastRenderSize
#include "corNgsild/ldTermId.h"                          // ldNodeRename

#include "v2Jexl.h"                                      // Own interface



// -----------------------------------------------------------------------------
//
// Jexl - the state of one evaluation
//
typedef struct Jexl
{
  const char*  p;           // the next character
  const char*  end;         // the end of the expression
  V2JexlLookup lookup;      // the context
  void*        lookupCtx;
  CorAlloc*    allocP;
  bool         failed;      // an evaluation failed - the value is null (a branch not taken does not count)
  bool         syntaxError; // the text is no expression - always null
  int          depth;       // expressions inside expressions, and signs before signs: depthMax at most
  unsigned long long bytesMax;  // allocP->bytesUsed may not pass it: more, and the evaluation fails
} Jexl;

//
// An expression and its value are as deep as the JSON the broker takes: 100 levels. The evaluation of one uses 16 MiB at most - a
// value can double with each transformation, and a request runs on a stack of 256 KiB
//
static const int    depthMax = 100;
static const size_t sizeMax  = 16 * 1024 * 1024;



// -----------------------------------------------------------------------------
//
// Operators - binary, JEXL's precedence; longest first, so '//' is not '/', '<=' not '<'
//
typedef enum OpId { OpOr, OpAnd, OpEq, OpNe, OpLe, OpGe, OpLt, OpGt, OpIn, OpAdd, OpSub, OpFloorDiv, OpMul, OpDiv, OpMod, OpPow } OpId;

typedef struct Op
{
  const char*  text;
  int          len;
  int          prec;
  OpId         id;
} Op;

static const Op opV[] =
{
  { "||", 2, 10, OpOr       },
  { "&&", 2, 10, OpAnd      },
  { "==", 2, 20, OpEq       },
  { "!=", 2, 20, OpNe       },
  { "<=", 2, 20, OpLe       },
  { ">=", 2, 20, OpGe       },
  { "//", 2, 40, OpFloorDiv },
  { "<",  1, 20, OpLt       },
  { ">",  1, 20, OpGt       },
  { "in", 2, 20, OpIn       },
  { "+",  1, 30, OpAdd      },
  { "-",  1, 30, OpSub      },
  { "*",  1, 40, OpMul      },
  { "/",  1, 40, OpDiv      },
  { "%",  1, 40, OpMod      },
  { "^",  1, 50, OpPow      },
  { NULL, 0,  0, OpOr       }
};



static CorNode* expression(Jexl* jP);



// -----------------------------------------------------------------------------
//
// Small helpers
//
static CorNode* failure(Jexl* jP)
{
  jP->failed = true;
  return NULL;
}

static CorNode* syntax(Jexl* jP)
{
  jP->syntaxError = true;
  jP->failed      = true;
  return NULL;
}

static bool enter(Jexl* jP)            // one level deeper; false: too deep, or too much memory - the expression is null
{
  if ((jP->depth >= depthMax) || (jP->allocP->bytesUsed > jP->bytesMax))
  {
    syntax(jP);
    return false;
  }

  ++jP->depth;
  return true;
}

static void skipSpace(Jexl* jP)
{
  while ((jP->p < jP->end) && ((*jP->p == ' ') || (*jP->p == '\t') || (*jP->p == '\n') || (*jP->p == '\r')))
    ++jP->p;
}

static bool next(Jexl* jP, char c)    // the next non-space character is c: taken
{
  skipSpace(jP);

  if ((jP->p < jP->end) && (*jP->p == c))
  {
    ++jP->p;
    return true;
  }

  return false;
}

static bool identStart(char c)
{
  return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || (c == '_') || (c == '$') || ((unsigned char) c >= 0x80);
}

static bool identChar(char c)
{
  return identStart(c) || ((c >= '0') && (c <= '9'));
}

static bool isNumber(CorNode* nodeP)
{
  return (nodeP != NULL) && ((nodeP->type == CorInt) || (nodeP->type == CorFloat));
}

static double numberOf(CorNode* nodeP)
{
  return (nodeP->type == CorInt) ? (double) nodeP->value.i : nodeP->value.f;
}

static bool isString(CorNode* nodeP)
{
  return (nodeP != NULL) && (nodeP->type == CorString);
}

static CorNode* nullNode(Jexl* jP)
{
  return corTreeNull(jP->allocP, NULL);
}

static CorNode* boolNode(Jexl* jP, bool b)
{
  return corTreeBoolean(jP->allocP, NULL, b);
}

static CorNode* stringNode(Jexl* jP, const char* s)
{
  return corTreeString(jP->allocP, NULL, s);
}



// -----------------------------------------------------------------------------
//
// numberNode - a number: an integer when it is one (JavaScript has one number type; 5.0 is 5); not finite: a failure
//
static CorNode* numberNode(Jexl* jP, double d)
{
  if (!isfinite(d))
    return failure(jP);

  if ((d == floor(d)) && (fabs(d) < 9007199254740992.0))
    return corTreeInteger(jP->allocP, NULL, (long long) d);

  return corTreeFloat(jP->allocP, NULL, d);
}



// -----------------------------------------------------------------------------
//
// v2DeeperThan -
//
bool v2DeeperThan(CorNode* valueP, int levels)
{
  if ((valueP->type != CorArray) && (valueP->type != CorObject))
    return false;

  if (levels == 0)
    return true;

  for (CorNode* childP = valueP->value.head; childP != NULL; childP = childP->next)
  {
    if (v2DeeperThan(childP, levels - 1) == true)
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// item - a value as an item of a new array or object: a copy, named (the values can be the context's own nodes)
//
static CorNode* item(Jexl* jP, CorNode* valueP, const char* name)
{
  if ((valueP != NULL) && (v2DeeperThan(valueP, depthMax - 1) == true))
  {
    syntax(jP);
    valueP = NULL;
  }

  CorNode* itemP = (valueP != NULL) ? corTreeClone(jP->allocP, valueP) : nullNode(jP);

  ldNodeRename(itemP, name);
  return itemP;
}



// -----------------------------------------------------------------------------
//
// textOf - a value (not NULL) as a text: a string as it is, a number as JavaScript writes it, anything else as JSON
//
static const char* textOf(Jexl* jP, CorNode* valueP)
{
  if (valueP->type == CorString)
    return valueP->value.s;

  if (valueP->type == CorFloat)                    // the shortest that reads back the same
  {
    char* buf = corAlloc(jP->allocP, 32);

    for (int precision = 15; precision <= 17; precision++)
    {
      snprintf(buf, 32, "%.*g", precision, valueP->value.f);
      if (strtod(buf, NULL) == valueP->value.f)
        break;
    }
    return buf;
  }

  char* json = corAlloc(jP->allocP, corJsonFastRenderSize(valueP) + 1);

  corJsonFastRender(valueP, json);
  return json;
}



// -----------------------------------------------------------------------------
//
// truthy - JavaScript's: false, 0, "", null and undefined are false
//
static bool truthy(CorNode* valueP)
{
  if (valueP == NULL)
    return false;

  switch (valueP->type)
  {
  case CorNull:     return false;
  case CorBoolean:  return valueP->value.b;
  case CorInt:      return valueP->value.i != 0;
  case CorFloat:    return valueP->value.f != 0;
  case CorString:   return valueP->value.s[0] != 0;
  default:          return true;
  }
}



// -----------------------------------------------------------------------------
//
// equal - two values: numbers by value, strings, booleans, null; arrays and objects by their JSON
//
static bool equal(Jexl* jP, CorNode* aP, CorNode* bP)
{
  if (isNumber(aP) && isNumber(bP))
    return numberOf(aP) == numberOf(bP);

  if (aP->type != bP->type)
    return false;

  switch (aP->type)
  {
  case CorString:   return strcmp(aP->value.s, bP->value.s) == 0;
  case CorBoolean:  return aP->value.b == bP->value.b;
  case CorNull:     return true;
  default:          return strcmp(textOf(jP, aP), textOf(jP, bP)) == 0;
  }
}



// -----------------------------------------------------------------------------
//
// utf8 - characters, not bytes: the count of a string's, the byte offset of the nth (the end if it has fewer)
//
static int utf8Count(const char* s)
{
  int n = 0;

  for (; *s != 0; s++)
  {
    if (((unsigned char) *s & 0xC0) != 0x80)
      ++n;
  }

  return n;
}

static int utf8Offset(const char* s, int n)
{
  int ix = 0;

  while ((s[ix] != 0) && (n > 0))
  {
    ++ix;
    while (((unsigned char) s[ix] & 0xC0) == 0x80)
      ++ix;
    --n;
  }

  return ix;
}

static char* substr(Jexl* jP, const char* s, int len)
{
  char* outP = corAlloc(jP->allocP, len + 1);

  memcpy(outP, s, len);
  outP[len] = 0;
  return outP;
}



// -----------------------------------------------------------------------------
//
// regexCheap - may regcomp have the regular expression? It follows the parentheses by recursion, and writes a{n} out as n a's: 100
//              levels and 10000 characters written out, at most
//
static bool regexCheap(const char* js)
{
  double costV[101];                              // what each open parenthesis has inside it so far
  double last    = 0;                             // the last character, class or parenthesis: what a {n} repeats
  int    level   = 0;
  bool   bracket = false;

  costV[0] = 0;

  for (const char* p = js; *p != 0; p++)
  {
    if (bracket == true)
    {
      bracket = (*p != ']') || (p[-1] == '[') || ((p[-1] == '^') && (p[-2] == '['));
      continue;
    }

    if (*p == '(')
    {
      if (level == 100)
        return false;
      costV[++level] = 1;
      continue;
    }

    if ((*p == '{') && (p[1] >= '0') && (p[1] <= '9'))
    {
      char*  endP;
      double n = strtod(&p[1], &endP);

      if ((*endP == ',') && (endP[1] >= '0') && (endP[1] <= '9'))
        n = strtod(&endP[1], &endP);

      costV[level] += last * n;
      last         *= n + 1;                      // a{2}{3}: regcomp takes one after the other

      endP += (*endP == ',') ? 1 : 0;             // a{2,}
      if (*endP == '}')
        p = endP;
    }
    else if ((*p == ')') && (level > 0))
    {
      last          = costV[level--];
      costV[level] += last;
    }
    else
    {
      bracket = (*p == '[');
      if ((*p == '\\') && (p[1] != 0))
        ++p;
      last          = 1;
      costV[level] += 1;
    }

    if (costV[level] > 10000)
      return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// regexCompile - a JavaScript regular expression as a POSIX extended one: \d \w \s and their negations as classes
//
static bool regexCompile(Jexl* jP, const char* js, regex_t* reP)
{
  if (regexCheap(js) == false)
    return false;

  int   len     = strlen(js);
  char* ere     = corAlloc(jP->allocP, len * 16 + 1);
  int   ix      = 0;
  bool  bracket = false;

  for (int jx = 0; jx < len; jx++)
  {
    char c = js[jx];

    if ((c == '\\') && (jx + 1 < len))
    {
      char        e    = js[++jx];
      const char* repl = NULL;

      switch (e)
      {
      case 'd':  repl = bracket ? "0-9"         : "[0-9]";              break;
      case 'D':  repl = bracket ? NULL          : "[^0-9]";             break;
      case 'w':  repl = bracket ? "A-Za-z0-9_"  : "[A-Za-z0-9_]";       break;
      case 'W':  repl = bracket ? NULL          : "[^A-Za-z0-9_]";      break;
      case 's':  repl = bracket ? "[:space:]"   : "[[:space:]]";        break;
      case 'S':  repl = bracket ? NULL          : "[^[:space:]]";       break;
      case 't':  repl = "\t";                                           break;
      case 'n':  repl = "\n";                                           break;
      }

      if (repl != NULL)
      {
        int n = strlen(repl);
        memcpy(&ere[ix], repl, n);
        ix += n;
      }
      else if ((e == 'D') || (e == 'W') || (e == 'S'))   // a negated class inside a bracket: POSIX has none
        return false;
      else if (bracket)                                  // a bracket takes its characters literally
        ere[ix++] = e;
      else
      {
        ere[ix++] = '\\';
        ere[ix++] = e;
      }
      continue;
    }

    if ((c == '[') && (bracket == false))
      bracket = true;
    else if ((c == ']') && bracket && (ix > 0) && (ere[ix - 1] != '[') && !((ix > 1) && (ere[ix - 1] == '^') && (ere[ix - 2] == '[')))
      bracket = false;

    ere[ix++] = c;
  }
  ere[ix] = 0;

  return regcomp(reP, ere, REG_EXTENDED) == 0;
}



// -----------------------------------------------------------------------------
//
// Transformations - Orion's (doc/orion-api.md, "Available Transformations"). The input and the arguments as evaluated
// (NULL: undefined); null when the input or an argument is not what the transformation takes
//
typedef CorNode* (*Transform)(Jexl* jP, CorNode* inP, CorNode** argV, int argN);

static CorNode* tCase(Jexl* jP, CorNode* inP, bool upper)
{
  if (!isString(inP))
    return nullNode(jP);

  char* s = corAllocStrdup(jP->allocP, inP->value.s);

  for (char* p = s; *p != 0; p++)
  {
    if (upper && (*p >= 'a') && (*p <= 'z'))
      *p -= 'a' - 'A';
    else if (!upper && (*p >= 'A') && (*p <= 'Z'))
      *p += 'a' - 'A';
  }

  return stringNode(jP, s);
}

static CorNode* tUppercase(Jexl* jP, CorNode* inP, CorNode** argV, int argN) { (void) argV; (void) argN; return tCase(jP, inP, true);  }
static CorNode* tLowercase(Jexl* jP, CorNode* inP, CorNode** argV, int argN) { (void) argV; (void) argN; return tCase(jP, inP, false); }

static CorNode* tSplit(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  if (!isString(inP) || (argN != 1) || !isString(argV[0]))
    return nullNode(jP);

  const char* s      = inP->value.s;
  const char* delim  = argV[0]->value.s;
  int         dLen   = strlen(delim);
  CorNode*    arrayP = corTreeArray(jP->allocP, NULL);

  if (dLen == 0)                                   // each character
  {
    while (*s != 0)
    {
      int n = utf8Offset(s, 1);
      corTreeChildAdd(arrayP, stringNode(jP, substr(jP, s, n)));
      s += n;
    }
    return arrayP;
  }

  for (;;)
  {
    const char* hitP = strstr(s, delim);
    int         n    = (hitP != NULL) ? (int) (hitP - s) : (int) strlen(s);

    corTreeChildAdd(arrayP, stringNode(jP, substr(jP, s, n)));
    if (hitP == NULL)
      break;
    s = hitP + dLen;
  }

  return arrayP;
}

static CorNode* tIndexOf(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  if (!isString(inP) || (argN != 1) || !isString(argV[0]))
    return nullNode(jP);

  const char* hitP = strstr(inP->value.s, argV[0]->value.s);

  if (hitP == NULL)
    return nullNode(jP);

  char* prefix = substr(jP, inP->value.s, hitP - inP->value.s);
  return corTreeInteger(jP->allocP, NULL, utf8Count(prefix));
}

static CorNode* tLen(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  (void) argV; (void) argN;

  if (isString(inP))
    return corTreeInteger(jP->allocP, NULL, utf8Count(inP->value.s));

  if ((inP != NULL) && (inP->type == CorArray))
  {
    int n = 0;
    for (CorNode* p = inP->value.head; p != NULL; p = p->next)
      ++n;
    return corTreeInteger(jP->allocP, NULL, n);
  }

  return nullNode(jP);
}

static CorNode* tTrim(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  (void) argV; (void) argN;

  if (!isString(inP))
    return nullNode(jP);

  const char* s = inP->value.s;
  int         n = strlen(s);

  while ((*s != 0) && (strchr(" \t\n\r\v\f", *s) != NULL))
  {
    ++s;
    --n;
  }
  while ((n > 0) && (strchr(" \t\n\r\v\f", s[n - 1]) != NULL))
    --n;

  return stringNode(jP, substr(jP, s, n));
}

static CorNode* tSubstring(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  if (!isString(inP) || (argN != 2) || !isNumber(argV[0]) || !isNumber(argV[1]))
    return nullNode(jP);

  int chars = utf8Count(inP->value.s);
  int from  = (int) numberOf(argV[0]);
  int to    = (int) numberOf(argV[1]);

  if ((from < 0) || (to < from) || (to > chars))
    return nullNode(jP);

  int fromIx = utf8Offset(inP->value.s, from);
  int toIx   = utf8Offset(inP->value.s, to);

  return stringNode(jP, substr(jP, &inP->value.s[fromIx], toIx - fromIx));
}

static CorNode* tIncludes(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  if ((argN != 1) || (argV[0] == NULL))
    return nullNode(jP);

  if (isString(inP) && isString(argV[0]))
    return boolNode(jP, strstr(inP->value.s, argV[0]->value.s) != NULL);

  if ((inP != NULL) && (inP->type == CorArray))
  {
    for (CorNode* p = inP->value.head; p != NULL; p = p->next)
    {
      if (equal(jP, p, argV[0]))
        return boolNode(jP, true);
    }
    return boolNode(jP, false);
  }

  return nullNode(jP);
}

static bool numericString(const char* s, double* dP)   // the whole string a number (spaces around it taken)
{
  char* endP;

  while ((*s == ' ') || (*s == '\t'))
    ++s;
  if (*s == 0)
    return false;

  *dP = strtod(s, &endP);
  while ((*endP == ' ') || (*endP == '\t'))
    ++endP;

  return (*endP == 0) && (endP != s);
}

static CorNode* tIsNaN(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  double d;
  (void) argV; (void) argN;

  if (isNumber(inP))
    return boolNode(jP, false);

  return boolNode(jP, !(isString(inP) && numericString(inP->value.s, &d)));
}

static CorNode* tParseInt(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  (void) argV; (void) argN;

  if (isNumber(inP))
    return numberNode(jP, trunc(numberOf(inP)));

  if (!isString(inP))
    return nullNode(jP);

  char*     endP;
  long long i = strtoll(inP->value.s, &endP, 10);

  return (endP == inP->value.s) ? nullNode(jP) : corTreeInteger(jP->allocP, NULL, i);
}

static CorNode* tParseFloat(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  (void) argV; (void) argN;

  if (isNumber(inP))
    return inP;

  if (!isString(inP))
    return nullNode(jP);

  char*  endP;
  double d = strtod(inP->value.s, &endP);

  if ((endP == inP->value.s) || !isfinite(d))      // inf, nan: a null, not a failure
    return nullNode(jP);

  return numberNode(jP, d);
}

static CorNode* tTypeOf(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  (void) argV; (void) argN;

  if (inP == NULL)
    return stringNode(jP, "Null");

  switch (inP->type)
  {
  case CorString:   return stringNode(jP, "String");
  case CorInt:
  case CorFloat:    return stringNode(jP, "Number");
  case CorBoolean:  return stringNode(jP, "Boolean");
  case CorObject:   return stringNode(jP, "Object");
  case CorArray:    return stringNode(jP, "Array");
  default:          return stringNode(jP, "Null");
  }
}

static CorNode* tToString(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  (void) argV; (void) argN;

  return (inP != NULL) ? stringNode(jP, textOf(jP, inP)) : nullNode(jP);
}

static CorNode* tToJson(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  (void) argV; (void) argN;

  if (!isString(inP))
    return nullNode(jP);

  CorJson  corJson;
  CorJson* corJsonP = corJsonCreate(&corJson, jP->allocP);
  CorNode* treeP    = corJsonParse(corJsonP, corAllocStrdup(jP->allocP, inP->value.s));   // the parse changes its input

  return (treeP != NULL) ? treeP : nullNode(jP);
}

typedef enum MathFn { MathFloor, MathCeil, MathRound, MathLog, MathLog10, MathLog2, MathSqrt } MathFn;

static CorNode* tMath(Jexl* jP, CorNode* inP, MathFn fn)
{
  if (!isNumber(inP))
    return nullNode(jP);

  double d = numberOf(inP);

  switch (fn)
  {
  case MathFloor:  d = floor(d);         break;
  case MathCeil:   d = ceil(d);          break;
  case MathRound:  d = floor(d + 0.5);   break;   // JavaScript's Math.round: half up
  case MathLog:    d = log(d);           break;
  case MathLog10:  d = log10(d);         break;
  case MathLog2:   d = log2(d);          break;
  case MathSqrt:   d = sqrt(d);          break;
  }

  if (!isfinite(d))
    return nullNode(jP);

  return numberNode(jP, d);
}

static CorNode* tFloor(Jexl* jP, CorNode* inP, CorNode** argV, int argN) { (void) argV; (void) argN; return tMath(jP, inP, MathFloor); }
static CorNode* tCeil(Jexl* jP, CorNode* inP, CorNode** argV, int argN)  { (void) argV; (void) argN; return tMath(jP, inP, MathCeil);  }
static CorNode* tRound(Jexl* jP, CorNode* inP, CorNode** argV, int argN) { (void) argV; (void) argN; return tMath(jP, inP, MathRound); }
static CorNode* tLog(Jexl* jP, CorNode* inP, CorNode** argV, int argN)   { (void) argV; (void) argN; return tMath(jP, inP, MathLog);   }
static CorNode* tLog10(Jexl* jP, CorNode* inP, CorNode** argV, int argN) { (void) argV; (void) argN; return tMath(jP, inP, MathLog10); }
static CorNode* tLog2(Jexl* jP, CorNode* inP, CorNode** argV, int argN)  { (void) argV; (void) argN; return tMath(jP, inP, MathLog2);  }
static CorNode* tSqrt(Jexl* jP, CorNode* inP, CorNode** argV, int argN)  { (void) argV; (void) argN; return tMath(jP, inP, MathSqrt);  }

static CorNode* tToFixed(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  if (!isNumber(inP) || (argN != 1) || !isNumber(argV[0]) || (numberOf(argV[0]) < 0) || (numberOf(argV[0]) > 20))
    return nullNode(jP);

  char buf[340];                                           // the longest: -DBL_MAX, 310 characters, and 20 decimals
  snprintf(buf, sizeof(buf), "%.*f", (int) numberOf(argV[0]), numberOf(inP));

  return numberNode(jP, strtod(buf, NULL));
}

static CorNode* tReplaceStr(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  if (!isString(inP) || (argN != 2) || !isString(argV[0]) || !isString(argV[1]))
    return nullNode(jP);

  const char* s      = inP->value.s;
  const char* from   = argV[0]->value.s;
  const char* to     = argV[1]->value.s;
  int         fLen   = strlen(from);
  int         tLen   = strlen(to);
  size_t      hits   = 0;

  if (fLen == 0)
    return inP;

  for (const char* p = strstr(s, from); p != NULL; p = strstr(p + fLen, from))
    ++hits;

  if (strlen(s) + hits * tLen > sizeMax)
    return syntax(jP);

  char* outP = corAlloc(jP->allocP, strlen(s) + hits * tLen + 1);
  int   ix   = 0;

  for (;;)
  {
    const char* hitP = strstr(s, from);
    int         n    = (hitP != NULL) ? (int) (hitP - s) : (int) strlen(s);

    memcpy(&outP[ix], s, n);
    ix += n;
    if (hitP == NULL)
      break;

    memcpy(&outP[ix], to, tLen);
    ix += tLen;
    s   = hitP + fLen;
  }
  outP[ix] = 0;

  return stringNode(jP, outP);
}

static CorNode* tReplaceRegex(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  regex_t re;

  if (!isString(inP) || (argN != 2) || !isString(argV[0]) || !isString(argV[1]) || !regexCompile(jP, argV[0]->value.s, &re))
    return nullNode(jP);

  const char* s     = inP->value.s;
  const char* to    = argV[1]->value.s;
  int         tLen  = strlen(to);
  size_t      size  = strlen(s) + 1;
  char*       outP  = NULL;
  size_t      ix    = 0;

  for (int pass = 0; pass < 2; pass++)            // the size, then the text
  {
    const char* p     = s;
    int         flags = 0;

    if (size > sizeMax)
    {
      regfree(&re);
      return syntax(jP);
    }

    if (pass == 1)
      outP = corAlloc(jP->allocP, size);
    ix = 0;

    regmatch_t m;
    while ((*p != 0) && (regexec(&re, p, 1, &m, flags) == 0))
    {
      int pre = m.rm_so;

      if (pass == 1)
      {
        memcpy(&outP[ix], p, pre);
        memcpy(&outP[ix + pre], to, tLen);
      }
      else
        size += tLen;

      ix += pre + tLen;

      if (m.rm_eo == m.rm_so)                     // an empty match: one character on, as it is
      {
        if (pass == 1)
          outP[ix] = p[m.rm_eo];
        ++ix;
        p += m.rm_eo + 1;
        if (pass == 0)
          ++size;
      }
      else
        p += m.rm_eo;

      flags = REG_NOTBOL;
    }

    int rest = strlen(p);
    if (pass == 1)
      memcpy(&outP[ix], p, rest + 1);
  }
  regfree(&re);

  return stringNode(jP, outP);
}

static CorNode* tMatchRegex(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  regex_t re;

  if (!isString(inP) || (argN != 1) || !isString(argV[0]) || !regexCompile(jP, argV[0]->value.s, &re))
    return nullNode(jP);

  CorNode*    arrayP = corTreeArray(jP->allocP, NULL);
  const char* p      = inP->value.s;
  int         flags  = 0;
  regmatch_t  m;

  while ((*p != 0) && (regexec(&re, p, 1, &m, flags) == 0))
  {
    if (m.rm_eo > m.rm_so)
      corTreeChildAdd(arrayP, stringNode(jP, substr(jP, &p[m.rm_so], m.rm_eo - m.rm_so)));

    p    += (m.rm_eo > m.rm_so) ? m.rm_eo : m.rm_eo + 1;
    flags = REG_NOTBOL;
  }
  regfree(&re);

  return arrayP;
}

static int items(CorNode* arrayP)
{
  int n = 0;

  for (CorNode* p = arrayP->value.head; p != NULL; p = p->next)
    ++n;

  return n;
}

static CorNode* itemAt(CorNode* arrayP, int ix)
{
  CorNode* p = arrayP->value.head;

  while ((p != NULL) && (ix-- > 0))
    p = p->next;

  return p;
}

typedef enum MapperKind { MapperString, MapperNumber, MapperThreshold } MapperKind;

static CorNode* tMapperOf(Jexl* jP, CorNode* inP, CorNode** argV, int argN, MapperKind kind)
{
  if ((argN != 2) || (argV[0] == NULL) || (argV[1] == NULL) || (argV[0]->type != CorArray) || (argV[1]->type != CorArray))
    return nullNode(jP);

  int values  = items(argV[0]);
  int choices = items(argV[1]);

  if (choices != values + ((kind == MapperThreshold) ? 1 : 0))
    return nullNode(jP);

  if ((kind == MapperString) && !isString(inP))
    return nullNode(jP);
  if ((kind != MapperString) && !isNumber(inP))
    return nullNode(jP);

  int ix = 0;
  for (CorNode* vP = argV[0]->value.head; vP != NULL; vP = vP->next, ix++)
  {
    if (kind == MapperString)
    {
      if (!isString(vP))
        return nullNode(jP);
      if (strcmp(vP->value.s, inP->value.s) == 0)
        return itemAt(argV[1], ix);
    }
    else if (!isNumber(vP))
      return nullNode(jP);
    else if (kind == MapperNumber)
    {
      if (floor(numberOf(vP) + 0.5) == floor(numberOf(inP) + 0.5))
        return itemAt(argV[1], ix);
    }
    else if (numberOf(inP) < numberOf(vP))
      return itemAt(argV[1], ix);
  }

  return (kind == MapperThreshold) ? itemAt(argV[1], values) : nullNode(jP);
}

static CorNode* tMapper(Jexl* jP, CorNode* inP, CorNode** argV, int argN)   { return tMapperOf(jP, inP, argV, argN, MapperString);    }
static CorNode* tNMapper(Jexl* jP, CorNode* inP, CorNode** argV, int argN)  { return tMapperOf(jP, inP, argV, argN, MapperNumber);    }
static CorNode* tThMapper(Jexl* jP, CorNode* inP, CorNode** argV, int argN) { return tMapperOf(jP, inP, argV, argN, MapperThreshold); }

static CorNode* tMembers(Jexl* jP, CorNode* inP, bool keys)
{
  if ((inP == NULL) || (inP->type != CorObject))
    return nullNode(jP);

  CorNode* arrayP = corTreeArray(jP->allocP, NULL);

  for (CorNode* p = inP->value.head; p != NULL; p = p->next)
    corTreeChildAdd(arrayP, keys ? stringNode(jP, p->name) : item(jP, p, NULL));

  return arrayP;
}

static CorNode* tValues(Jexl* jP, CorNode* inP, CorNode** argV, int argN) { (void) argV; (void) argN; return tMembers(jP, inP, false); }
static CorNode* tKeys(Jexl* jP, CorNode* inP, CorNode** argV, int argN)   { (void) argV; (void) argN; return tMembers(jP, inP, true);  }

static int doubleCompare(const void* a, const void* b)
{
  double x = *(const double*) a;
  double y = *(const double*) b;

  return (x < y) ? -1 : (x > y) ? 1 : 0;
}

static int stringCompare(const void* a, const void* b)
{
  return strcmp(*(const char* const*) a, *(const char* const*) b);
}

typedef enum ArrFn { ArrSum, ArrAvg, ArrMax, ArrMin, ArrMed, ArrSort } ArrFn;

static CorNode* tArr(Jexl* jP, CorNode* inP, ArrFn fn)
{
  if ((inP == NULL) || (inP->type != CorArray) || (inP->value.head == NULL))
    return ((fn == ArrSort) && (inP != NULL) && (inP->type == CorArray)) ? corTreeArray(jP->allocP, NULL) : nullNode(jP);

  int     n       = items(inP);
  double* dV      = (double*) corAlloc(jP->allocP, n * sizeof(double));
  int     ix      = 0;
  bool    strings = (fn == ArrSort) && isString(inP->value.head);

  for (CorNode* p = inP->value.head; p != NULL; p = p->next, ix++)
  {
    if (strings ? !isString(p) : !isNumber(p))
      return nullNode(jP);
    if (!strings)
      dV[ix] = numberOf(p);
  }

  if (strings)                                     // arrSort of strings
  {
    const char** sV = (const char**) corAlloc(jP->allocP, n * sizeof(char*));

    ix = 0;
    for (CorNode* p = inP->value.head; p != NULL; p = p->next)
      sV[ix++] = p->value.s;

    qsort(sV, n, sizeof(char*), stringCompare);

    CorNode* arrayP = corTreeArray(jP->allocP, NULL);
    for (ix = 0; ix < n; ix++)
      corTreeChildAdd(arrayP, stringNode(jP, sV[ix]));
    return arrayP;
  }

  double result = 0;

  switch (fn)
  {
  case ArrSum:
  case ArrAvg:
    for (ix = 0; ix < n; ix++)
      result += dV[ix];
    if (fn == ArrAvg)
      result /= n;
    break;

  case ArrMax:
  case ArrMin:
    result = dV[0];
    for (ix = 1; ix < n; ix++)
    {
      if ((fn == ArrMax) ? (dV[ix] > result) : (dV[ix] < result))
        result = dV[ix];
    }
    break;

  case ArrMed:
  case ArrSort:
    qsort(dV, n, sizeof(double), doubleCompare);
    if (fn == ArrMed)
      result = (n % 2 == 1) ? dV[n / 2] : (dV[n / 2 - 1] + dV[n / 2]) / 2;
    else
    {
      CorNode* arrayP = corTreeArray(jP->allocP, NULL);
      for (ix = 0; ix < n; ix++)
        corTreeChildAdd(arrayP, numberNode(jP, dV[ix]));
      return arrayP;
    }
    break;
  }

  return numberNode(jP, result);
}

static CorNode* tArrSum(Jexl* jP, CorNode* inP, CorNode** argV, int argN)  { (void) argV; (void) argN; return tArr(jP, inP, ArrSum);  }
static CorNode* tArrAvg(Jexl* jP, CorNode* inP, CorNode** argV, int argN)  { (void) argV; (void) argN; return tArr(jP, inP, ArrAvg);  }
static CorNode* tArrMax(Jexl* jP, CorNode* inP, CorNode** argV, int argN)  { (void) argV; (void) argN; return tArr(jP, inP, ArrMax);  }
static CorNode* tArrMin(Jexl* jP, CorNode* inP, CorNode** argV, int argN)  { (void) argV; (void) argN; return tArr(jP, inP, ArrMin);  }
static CorNode* tArrMed(Jexl* jP, CorNode* inP, CorNode** argV, int argN)  { (void) argV; (void) argN; return tArr(jP, inP, ArrMed);  }
static CorNode* tArrSort(Jexl* jP, CorNode* inP, CorNode** argV, int argN) { (void) argV; (void) argN; return tArr(jP, inP, ArrSort); }

static CorNode* tArrReverse(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  (void) argV; (void) argN;

  if ((inP == NULL) || (inP->type != CorArray))
    return nullNode(jP);

  int       n  = items(inP);
  CorNode** vV = (CorNode**) corAlloc(jP->allocP, (n + 1) * sizeof(CorNode*));
  int       ix = 0;

  for (CorNode* p = inP->value.head; p != NULL; p = p->next)
    vV[ix++] = p;

  CorNode* arrayP = corTreeArray(jP->allocP, NULL);
  while (ix > 0)
    corTreeChildAdd(arrayP, item(jP, vV[--ix], NULL));

  return arrayP;
}

static CorNode* tNow(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  (void) argV; (void) argN;

  if (!isNumber(inP))
    return nullNode(jP);

  return numberNode(jP, (double) time(NULL) + numberOf(inP));
}

static CorNode* tToIsoString(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  (void) argV; (void) argN;

  if (!isNumber(inP))
    return nullNode(jP);

  time_t    t = (time_t) floor(numberOf(inP));
  struct tm tm;
  char*     buf = corAlloc(jP->allocP, 40);

  if (gmtime_r(&t, &tm) == NULL)
    return nullNode(jP);

  strftime(buf, 40, "%Y-%m-%dT%H:%M:%S+00:00", &tm);
  return stringNode(jP, buf);
}

static CorNode* tGetTime(Jexl* jP, CorNode* inP, CorNode** argV, int argN)
{
  (void) argV; (void) argN;

  if (!isString(inP))
    return nullNode(jP);

  struct tm   tm      = { 0 };
  int         n       = 0;
  double      frac    = 0;
  const char* s       = inP->value.s;
  int         offset  = 0;

  if (sscanf(s, "%4d-%2d-%2d%n", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &n) != 3)
    return nullNode(jP);
  s += n;

  if ((*s == 'T') || (*s == ' '))
  {
    n = 0;
    if (sscanf(s + 1, "%2d:%2d:%2d%n", &tm.tm_hour, &tm.tm_min, &tm.tm_sec, &n) != 3)
      return nullNode(jP);
    s += 1 + n;

    if (*s == '.')
    {
      char* endP;
      frac = strtod(s, &endP);
      s    = endP;
    }

    if ((*s == '+') || (*s == '-'))
    {
      int hh = 0, mm = 0;
      int sign = (*s == '-') ? -1 : 1;

      if ((sscanf(s + 1, "%2d:%2d", &hh, &mm) != 2) && (sscanf(s + 1, "%2d%2d", &hh, &mm) != 2))
        return nullNode(jP);
      offset = sign * (hh * 3600 + mm * 60);
      s      = s + strlen(s);
    }
    else if (*s == 'Z')
      ++s;
  }

  if (*s != 0)
    return nullNode(jP);

  tm.tm_year -= 1900;
  tm.tm_mon  -= 1;

  struct tm given = tm;                           // timegm makes a date that is none another one: February 30 is March 2
  time_t    t     = timegm(&tm);

  if ((tm.tm_mon != given.tm_mon) || (tm.tm_mday != given.tm_mday) || (tm.tm_hour != given.tm_hour) || (tm.tm_min != given.tm_min))
    return nullNode(jP);

  return numberNode(jP, (double) (t - offset) + frac);
}



// -----------------------------------------------------------------------------
//
// transformV - by name
//
typedef struct TransformEntry
{
  const char*  name;
  Transform    fn;
} TransformEntry;

static const TransformEntry transformV[] =
{
  { "uppercase",    tUppercase    },
  { "lowercase",    tLowercase    },
  { "split",        tSplit        },
  { "indexOf",      tIndexOf      },
  { "len",          tLen          },
  { "trim",         tTrim         },
  { "substring",    tSubstring    },
  { "includes",     tIncludes     },
  { "isNaN",        tIsNaN        },
  { "parseInt",     tParseInt     },
  { "parseFloat",   tParseFloat   },
  { "typeOf",       tTypeOf       },
  { "toString",     tToString     },
  { "toJson",       tToJson       },
  { "floor",        tFloor        },
  { "ceil",         tCeil         },
  { "round",        tRound        },
  { "toFixed",      tToFixed      },
  { "log",          tLog          },
  { "log10",        tLog10        },
  { "log2",         tLog2         },
  { "sqrt",         tSqrt         },
  { "replaceStr",   tReplaceStr   },
  { "replaceRegex", tReplaceRegex },
  { "matchRegex",   tMatchRegex   },
  { "mapper",       tMapper       },
  { "nMapper",      tNMapper      },
  { "thMapper",     tThMapper     },
  { "values",       tValues       },
  { "keys",         tKeys         },
  { "arrSum",       tArrSum       },
  { "arrAvg",       tArrAvg       },
  { "arrMax",       tArrMax       },
  { "arrMin",       tArrMin       },
  { "arrMed",       tArrMed       },
  { "arrSort",      tArrSort      },
  { "arrReverse",   tArrReverse   },
  { "now",          tNow          },
  { "toIsoString",  tToIsoString  },
  { "getTime",      tGetTime      },
  { NULL,           NULL          }
};



// -----------------------------------------------------------------------------
//
// identifier - the name at the cursor (NULL if there is none), taken
//
static char* identifier(Jexl* jP)
{
  skipSpace(jP);

  if ((jP->p >= jP->end) || !identStart(*jP->p))
    return NULL;

  const char* start = jP->p;
  while ((jP->p < jP->end) && identChar(*jP->p))
    ++jP->p;

  return substr(jP, start, jP->p - start);
}



// -----------------------------------------------------------------------------
//
// stringLiteral - '...' or "...", the cursor on the quote; JEXL's escapes: \<quote> and \\ (any other \x as it is)
//
static CorNode* stringLiteral(Jexl* jP)
{
  char        quote = *jP->p++;
  const char* start = jP->p;
  char*       outP;
  int         ix    = 0;

  while ((jP->p < jP->end) && (*jP->p != quote))
    jP->p += ((*jP->p == '\\') && (jP->p + 1 < jP->end)) ? 2 : 1;

  if (jP->p >= jP->end)
    return syntax(jP);

  outP = corAlloc(jP->allocP, jP->p - start + 1);
  for (const char* p = start; p < jP->p; p++)
  {
    if ((*p == '\\') && ((p[1] == quote) || (p[1] == '\\')))
      ++p;
    outP[ix++] = *p;
  }
  outP[ix] = 0;
  ++jP->p;

  return stringNode(jP, outP);
}



// -----------------------------------------------------------------------------
//
// member - a value's member (an object's) or item (an array's, a string's character); undefined if it has none
//
static CorNode* member(Jexl* jP, CorNode* valueP, CorNode* keyP)
{
  if ((valueP == NULL) || (keyP == NULL))
    return NULL;

  if ((valueP->type == CorObject) && isString(keyP))
    return corTreeLookup(valueP, keyP->value.s);

  if (isNumber(keyP) && ((valueP->type == CorArray) || (valueP->type == CorString)))
  {
    double d = numberOf(keyP);

    if ((d < 0) || (d != floor(d)) || (d > INT_MAX))
      return NULL;

    if (valueP->type == CorArray)
      return itemAt(valueP, (int) d);

    int chars = utf8Count(valueP->value.s);
    if ((int) d >= chars)
      return NULL;

    int from = utf8Offset(valueP->value.s, (int) d);
    return stringNode(jP, substr(jP, &valueP->value.s[from], utf8Offset(&valueP->value.s[from], 1)));
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// primary - a literal, an identifier or ( expression )
//
static CorNode* primary(Jexl* jP)
{
  skipSpace(jP);

  if (jP->p >= jP->end)
    return syntax(jP);

  char c = *jP->p;

  if (c == '(')
  {
    ++jP->p;
    CorNode* valueP = expression(jP);
    return next(jP, ')') ? valueP : syntax(jP);
  }

  if ((c == '\'') || (c == '"'))
    return stringLiteral(jP);

  if (((c >= '0') && (c <= '9')) || ((c == '.') && (jP->p + 1 < jP->end) && (jP->p[1] >= '0') && (jP->p[1] <= '9')))
  {
    const char* start = jP->p;

    while ((jP->p < jP->end) && (((*jP->p >= '0') && (*jP->p <= '9')) || (*jP->p == '.')))
      ++jP->p;

    char*  text = substr(jP, start, jP->p - start);
    char*  endP;
    double d    = strtod(text, &endP);

    return (*endP == 0) ? numberNode(jP, d) : syntax(jP);
  }

  if (c == '[')                                   // an array
  {
    CorNode* arrayP = corTreeArray(jP->allocP, NULL);

    ++jP->p;
    if (next(jP, ']'))
      return arrayP;

    do
    {
      CorNode* valueP = expression(jP);
      if (jP->syntaxError)
        return NULL;
      corTreeChildAdd(arrayP, item(jP, valueP, NULL));
    } while (next(jP, ','));

    return next(jP, ']') ? arrayP : syntax(jP);
  }

  if (c == '{')                                   // an object
  {
    CorNode* objectP = corTreeObject(jP->allocP, NULL);

    ++jP->p;
    if (next(jP, '}'))
      return objectP;

    do
    {
      char* key;

      skipSpace(jP);
      if ((jP->p < jP->end) && ((*jP->p == '\'') || (*jP->p == '"')))
      {
        CorNode* keyP = stringLiteral(jP);
        key = (keyP != NULL) ? keyP->value.s : NULL;
      }
      else
        key = identifier(jP);

      if ((key == NULL) || !next(jP, ':'))
        return syntax(jP);

      CorNode* valueP = expression(jP);
      if (jP->syntaxError)
        return NULL;
      corTreeChildAdd(objectP, item(jP, valueP, key));
    } while (next(jP, ','));

    return next(jP, '}') ? objectP : syntax(jP);
  }

  char* name = identifier(jP);

  if (name == NULL)
    return syntax(jP);

  if (strcmp(name, "true") == 0)   return boolNode(jP, true);
  if (strcmp(name, "false") == 0)  return boolNode(jP, false);
  if (strcmp(name, "null") == 0)   return nullNode(jP);

  return jP->lookup(jP->lookupCtx, name);         // NULL: undefined
}



// -----------------------------------------------------------------------------
//
// postfix - a primary and its members (.name, [expression]) and transformations (|name, |name(arguments))
//
static CorNode* postfix(Jexl* jP)
{
  CorNode* valueP = primary(jP);

  while (jP->syntaxError == false)
  {
    skipSpace(jP);
    if (jP->p >= jP->end)
      break;

    char c = *jP->p;

    if (c == '.')
    {
      ++jP->p;
      char* name = identifier(jP);

      if (name == NULL)
        return syntax(jP);

      valueP = member(jP, valueP, stringNode(jP, name));
    }
    else if (c == '[')
    {
      ++jP->p;
      CorNode* keyP = expression(jP);

      if (!next(jP, ']'))
        return syntax(jP);

      valueP = member(jP, valueP, keyP);
    }
    else if ((c == '|') && ((jP->p + 1 >= jP->end) || (jP->p[1] != '|')))
    {
      ++jP->p;
      char* name = identifier(jP);

      if (name == NULL)
        return syntax(jP);

      CorNode* argV[8];
      int      argN = 0;

      if (next(jP, '('))
      {
        if (!next(jP, ')'))
        {
          do
          {
            CorNode* argP = expression(jP);

            if (jP->syntaxError || (argN == 8))
              return syntax(jP);
            argV[argN++] = argP;
          } while (next(jP, ','));

          if (!next(jP, ')'))
            return syntax(jP);
        }
      }

      int ix;
      for (ix = 0; transformV[ix].name != NULL; ix++)
      {
        if (strcmp(transformV[ix].name, name) == 0)
          break;
      }

      if (transformV[ix].name == NULL)            // unknown: a failure
        valueP = failure(jP);
      else
        valueP = transformV[ix].fn(jP, valueP, argV, argN);
    }
    else
      break;
  }

  return valueP;
}



// -----------------------------------------------------------------------------
//
// unary - ! and -, then a postfix
//
static CorNode* unary(Jexl* jP)
{
  if (next(jP, '!'))
  {
    if (enter(jP) == false)
      return NULL;

    CorNode* valueP = unary(jP);

    --jP->depth;
    return boolNode(jP, !truthy(valueP));
  }

  skipSpace(jP);
  if ((jP->p < jP->end) && (*jP->p == '-'))
  {
    ++jP->p;
    if (enter(jP) == false)
      return NULL;

    CorNode* valueP = unary(jP);

    --jP->depth;
    return isNumber(valueP) ? numberNode(jP, -numberOf(valueP)) : failure(jP);
  }

  return postfix(jP);
}



// -----------------------------------------------------------------------------
//
// opAt - the binary operator at the cursor, not taken (NULL: none). 'in' only as a word
//
static const Op* opAt(Jexl* jP)
{
  skipSpace(jP);

  for (const Op* opP = opV; opP->text != NULL; opP++)
  {
    if ((jP->end - jP->p >= opP->len) && (strncmp(jP->p, opP->text, opP->len) == 0))
    {
      if ((opP->id == OpIn) && (jP->p + 2 < jP->end) && identChar(jP->p[2]))
        continue;
      return opP;
    }
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// binaryApply - a binary operator on two values (NULL: undefined)
//
static CorNode* binaryApply(Jexl* jP, OpId op, CorNode* aP, CorNode* bP)
{
  if (op == OpNe)                                 // undefined is null here (Orion's: A != null ? 1 : 0 is 0)
  {
    CorNode* x = (aP != NULL) ? aP : nullNode(jP);
    CorNode* y = (bP != NULL) ? bP : nullNode(jP);
    return boolNode(jP, !equal(jP, x, y));
  }

  if ((aP == NULL) || (bP == NULL))               // any other operation on undefined fails
    return failure(jP);

  switch (op)
  {
  case OpEq:
    return boolNode(jP, equal(jP, aP, bP));

  case OpLt:
  case OpLe:
  case OpGt:
  case OpGe:
  {
    int cmp;

    if (isNumber(aP) && isNumber(bP))
      cmp = (numberOf(aP) < numberOf(bP)) ? -1 : (numberOf(aP) > numberOf(bP)) ? 1 : 0;
    else if (isString(aP) && isString(bP))
      cmp = strcmp(aP->value.s, bP->value.s);
    else
      return failure(jP);

    bool b = (op == OpLt) ? (cmp < 0) : (op == OpLe) ? (cmp <= 0) : (op == OpGt) ? (cmp > 0) : (cmp >= 0);
    return boolNode(jP, b);
  }

  case OpIn:
    if (isString(aP) && isString(bP))
      return boolNode(jP, strstr(bP->value.s, aP->value.s) != NULL);
    if (bP->type == CorArray)
    {
      for (CorNode* p = bP->value.head; p != NULL; p = p->next)
      {
        if (equal(jP, aP, p))
          return boolNode(jP, true);
      }
      return boolNode(jP, false);
    }
    return failure(jP);

  case OpAdd:
    if (isString(aP) || isString(bP))
    {
      const char* x  = textOf(jP, aP);
      const char* y  = textOf(jP, bP);
      int         xn = strlen(x);
      int         yn = strlen(y);
      char*       s  = corAlloc(jP->allocP, xn + yn + 1);

      memcpy(s, x, xn);
      memcpy(&s[xn], y, yn + 1);
      return stringNode(jP, s);
    }
    // FALLTHROUGH: numbers
  default:
    break;
  }

  if (!isNumber(aP) || !isNumber(bP))
    return failure(jP);

  double x = numberOf(aP);
  double y = numberOf(bP);

  switch (op)
  {
  case OpAdd:       return numberNode(jP, x + y);
  case OpSub:       return numberNode(jP, x - y);
  case OpMul:       return numberNode(jP, x * y);
  case OpDiv:       return numberNode(jP, x / y);
  case OpFloorDiv:  return numberNode(jP, floor(x / y));
  case OpMod:       return numberNode(jP, fmod(x, y));
  case OpPow:       return numberNode(jP, pow(x, y));
  default:          return failure(jP);
  }
}



// -----------------------------------------------------------------------------
//
// binary - operators of a precedence of minPrec or more, left to right. || and && take a failure of the operand they do
//          not give (JavaScript's short circuit)
//
static CorNode* binary(Jexl* jP, int minPrec)
{
  CorNode* leftP = unary(jP);

  while (jP->syntaxError == false)
  {
    const Op* opP = opAt(jP);

    if ((opP == NULL) || (opP->prec < minPrec))
      break;

    jP->p += opP->len;

    bool     failedBefore = jP->failed;
    CorNode* rightP       = binary(jP, opP->prec + 1);

    if (jP->syntaxError)
      return NULL;

    if (opP->id == OpOr)
    {
      if (truthy(leftP))
        jP->failed = failedBefore;
      else
        leftP = rightP;
    }
    else if (opP->id == OpAnd)
    {
      if (!truthy(leftP))
        jP->failed = failedBefore;
      else
        leftP = rightP;
    }
    else
      leftP = binaryApply(jP, opP->id, leftP, rightP);
  }

  return leftP;
}



// -----------------------------------------------------------------------------
//
// expression - a ternary (condition ? a : b) or a binary; the failure of the branch not taken does not count. Everything that nests
//              does it through here, or through unary: the levels are counted there
//
static CorNode* ternary(Jexl* jP);

static CorNode* expression(Jexl* jP)
{
  if (enter(jP) == false)
    return NULL;

  CorNode* valueP = ternary(jP);

  --jP->depth;
  return valueP;
}

static CorNode* ternary(Jexl* jP)
{
  CorNode* condP = binary(jP, 0);

  if (jP->syntaxError || !next(jP, '?'))
    return condP;

  bool     failedBefore = jP->failed;
  CorNode* aP           = expression(jP);
  bool     aFailed      = jP->failed;

  if (!next(jP, ':'))
    return syntax(jP);

  jP->failed = failedBefore;

  CorNode* bP      = expression(jP);
  bool     bFailed = jP->failed;

  if (truthy(condP))
  {
    jP->failed = aFailed;
    return aP;
  }

  jP->failed = bFailed;
  return bP;
}



// -----------------------------------------------------------------------------
//
// v2JexlEval -
//
CorNode* v2JexlEval(const char* expr, int len, V2JexlLookup lookup, void* lookupCtx, CorAlloc* allocP)
{
  Jexl jexl = { expr, expr + len, lookup, lookupCtx, allocP, false, false, 0, allocP->bytesUsed + sizeMax };

  CorNode* valueP = expression(&jexl);

  skipSpace(&jexl);
  if (jexl.p < jexl.end)                          // something after the expression
    jexl.failed = true;

  if (jexl.failed || jexl.syntaxError)            // a syntax error in a branch not taken too
    return corTreeNull(allocP, NULL);

  return valueP;
}
