//
// FILE            v2Q.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <stdlib.h>                                     // strtod
#include <string.h>                                     // strcmp, strlen, memcpy, strncmp
#include <strings.h>                                    // strcasecmp, strncasecmp

#include "corAlloc/corAllocLib.h"                       // corAlloc
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild, ldParamHook
#include "corNgsild/ldQParse.h"                         // ldQParse
#include "corNgsild/ldExpandParams.h"                   // ldExpandParamsQ
#include "corNgsild/ldError.h"                          // ldError
#include "corNgsild/LdProblem.h"                        // LD_ERROR_*

#include "v2Headers.h"                                  // v2HeaderValue
#include "v2Options.h"                                  // v2OptionsSet
#include "v2Q.h"                                        // Own interface



// -----------------------------------------------------------------------------
//
// v2FeatureOn - is the NGSI-LD version of 'feature' asked for, in the request header NGSILD-Features?
//
// The header is a comma-separated list of the features for which the request takes NGSI-LD's version instead of
// NGSIv2's. Today the only one is "q".
//
bool v2FeatureOn(const char* feature)
{
  const char* value = v2HeaderValue("NGSILD-Features");

  if (value == NULL)
    return false;

  int len = strlen(feature);

  while (*value != 0)
  {
    while ((*value == ' ') || (*value == ','))
      ++value;

    const char* start = value;

    while ((*value != 0) && (*value != ',') && (*value != ' '))
      ++value;

    if ((value - start == len) && (strncasecmp(start, feature, len) == 0))
      return true;
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// v2FeaturesCheck - every name in NGSILD-Features must be a known feature
//
bool v2FeaturesCheck(void)
{
  const char* value = v2HeaderValue("NGSILD-Features");

  if (value == NULL)
    return true;

  while (*value != 0)
  {
    while ((*value == ' ') || (*value == ','))
      ++value;

    const char* start = value;

    while ((*value != 0) && (*value != ',') && (*value != ' '))
      ++value;

    int len = value - start;

    if (len == 0)
      continue;

    if ((len == 1) && (*start == 'q'))
      continue;

    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "NGSILD-Features: unknown feature '%.*s' (known: q)", len, start);
    return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// v2ParamHook - the URL-parameter hook of the NGSIv2 query route
//
// q is NGSI-LD's q only when the request asks for it (NGSILD-Features: q). Otherwise it is NGSIv2's Simple Query
// Language, which NGSI-LD's parser must not see: q and mq are kept as sent, and v2QSet translates them in the
// routine. georel and geometry are NGSIv2's with coords, NGSI-LD's with coordinates: kept as sent too, for v2GeoSet.
// options is NGSIv2's (v2Options.c).
// Every other parameter means the same in both APIs and goes to the broker's hook.
//
void v2ParamHook(const char* name, const char* value)
{
  if ((name[0] == 'q') && (name[1] == 0) && (v2FeatureOn("q") == false))
    corNgsild.q = (char*) value;
  else if (strcmp(name, "mq") == 0)
    corNgsild.mq = (char*) value;
  else if (strcmp(name, "georel") == 0)      // NGSIv2's or NGSI-LD's, depending on coords/coordinates: v2GeoSet
    corNgsild.georel = (char*) value;
  else if (strcmp(name, "geometry") == 0)    // the same
    corNgsild.geometry = (char*) value;
  else if (strcmp(name, "options") == 0)     // NGSIv2's: keyValues, values, unique, count
    v2OptionsSet(value);
  else
    ldParamHook(name, value);
}



// -----------------------------------------------------------------------------
//
// Out - the translated q, written at a tracked offset
//
typedef struct Out
{
  char* buf;
  int   ix;
} Out;



static void outChar(Out* outP, char c)                         { outP->buf[outP->ix++] = c; }
static void outMem(Out* outP, const char* s, int len)          { memcpy(&outP->buf[outP->ix], s, len); outP->ix += len; }



// -----------------------------------------------------------------------------
//
// qError - the translation's 400
//
static bool qError(const char* param, const char* detail, const char* at)
{
  ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid query", "%s: %s, at '%s'", param, detail, at);
  return false;
}



// -----------------------------------------------------------------------------
//
// nameCharOk - a character an attribute or metadata name may have in the translated q
//
static bool nameCharOk(char c)
{
  return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '_') || (c == '-');
}



// -----------------------------------------------------------------------------
//
// opAt - the length of the NGSIv2 operator at s (0: none), and its NGSI-LD spelling in *ldOpP
//
static int opAt(const char* s, const char** ldOpP)
{
  if ((s[0] == '=') && (s[1] == '=')) { *ldOpP = "==";  return 2; }
  if ((s[0] == '!') && (s[1] == '=')) { *ldOpP = "!=";  return 2; }
  if ((s[0] == '>') && (s[1] == '=')) { *ldOpP = ">=";  return 2; }
  if ((s[0] == '<') && (s[1] == '=')) { *ldOpP = "<=";  return 2; }
  if ((s[0] == '~') && (s[1] == '=')) { *ldOpP = "~=";  return 2; }
  if (s[0] == '>')                    { *ldOpP = ">";   return 1; }
  if (s[0] == '<')                    { *ldOpP = "<";   return 1; }
  if (s[0] == ':')                    { *ldOpP = "==";  return 1; }

  return 0;
}



// -----------------------------------------------------------------------------
//
// pathTranslate - an NGSIv2 attribute path, s up to end, as NGSI-LD's
//
// q:  attr.a.b       ->  attr[a][b]           (a path into the attribute's value)
// mq: attr.md.a.b    ->  attr.md[a][b]        (the metadata is a sub-attribute)
//
// A token may be single-quoted to hold a dot ('a.b'.c); NGSI-LD's q has no way to name an attribute with a dot, so
// such a name is a 400 - as is any character NGSI-LD's q has no room for.
//
static bool pathTranslate(Out* outP, const char* s, const char* end, bool mq, const char* param)
{
  const char* path    = s;
  int         tokenNo = 0;

  while (s < end)
  {
    const char* start;
    const char* stop;

    if (*s == '\'')
    {
      start = ++s;
      while ((s < end) && (*s != '\''))
        ++s;
      if (s == end)
        return qError(param, "unterminated quote in attribute path", start - 1);
      stop = s++;
    }
    else
    {
      start = s;
      while ((s < end) && (*s != '.'))
        ++s;
      stop = s;
    }

    if (stop == start)
      return qError(param, "empty name in attribute path", start);

    for (const char* cP = start; cP < stop; ++cP)
    {
      if (nameCharOk(*cP) == false)
        return qError(param, "a name in the attribute path has a character NGSI-LD's q cannot hold", start);
    }

    if (tokenNo == 0)
      outMem(outP, start, stop - start);
    else if ((tokenNo == 1) && (mq == true))
    {
      outChar(outP, '.');
      outMem(outP, start, stop - start);
    }
    else
    {
      outChar(outP, '[');
      outMem(outP, start, stop - start);
      outChar(outP, ']');
    }

    ++tokenNo;

    if (s < end)
    {
      if (*s != '.')
        return qError(param, "a quoted name must be followed by '.' or an operator", s);
      ++s;
      if (s == end)
        return qError(param, "attribute path ends in '.'", s - 1);
    }
  }

  if ((mq == true) && (tokenNo < 2))
    return qError(param, "a metadata path is attribute.metadata", path);

  return true;
}



// -----------------------------------------------------------------------------
//
// isNumber - the whole of s..end is a JSON-style number
//
static bool isNumber(const char* s, const char* end)
{
  char buf[64];
  int  len = end - s;

  if ((len == 0) || (len >= (int) sizeof(buf)))
    return false;

  for (const char* cP = s; cP < end; ++cP)
  {
    if (((*cP < '0') || (*cP > '9')) && (*cP != '-') && (*cP != '+') && (*cP != '.') && (*cP != 'e') && (*cP != 'E'))
      return false;
  }

  memcpy(buf, s, len);
  buf[len] = 0;

  char* rest;
  strtod(buf, &rest);

  return (*rest == 0);
}



// -----------------------------------------------------------------------------
//
// atomTranslate - one NGSIv2 value (s up to end) as an NGSI-LD one
//
// 'text'          a string: "text"
// a number        a number
// true, false     a boolean
// anything else   a string: "anything else" - NGSI-LD's q has strings only double-quoted
//
static bool atomTranslate(Out* outP, const char* s, const char* end, const char* param)
{
  if (s == end)
    return qError(param, "empty value", s);

  if (*s == '\'')
  {
    if ((end - s < 2) || (end[-1] != '\''))
      return qError(param, "unterminated quote in value", s);
    ++s;
    --end;
  }
  else if (isNumber(s, end) == true)
  {
    outMem(outP, s, end - s);
    return true;
  }
  else if (((end - s == 4) && (strncmp(s, "true", 4) == 0)) || ((end - s == 5) && (strncmp(s, "false", 5) == 0)))
  {
    outMem(outP, s, end - s);
    return true;
  }

  for (const char* cP = s; cP < end; ++cP)
  {
    if (*cP == '"')
      return qError(param, "a value with a double quote cannot be expressed in NGSI-LD's q", s);
  }

  outChar(outP, '"');
  outMem(outP, s, end - s);
  outChar(outP, '"');

  return true;
}



// -----------------------------------------------------------------------------
//
// valueEnd - where the value element starting at s ends: at the first ',' or '..' outside single quotes, or at end
//
static const char* valueEnd(const char* s, const char* end)
{
  bool quoted = false;

  while (s < end)
  {
    if (*s == '\'')
      quoted = !quoted;
    else if ((quoted == false) && ((*s == ',') || ((*s == '.') && (s + 1 < end) && (s[1] == '.'))))
      return s;
    ++s;
  }

  return end;
}



// -----------------------------------------------------------------------------
//
// valueTranslate - the right-hand side of a statement: a value, a comma-separated list, or a range a..b
//
static bool valueTranslate(Out* outP, const char* s, const char* end, const char* ldOp, const char* param)
{
  bool list = (strcmp(ldOp, "==") == 0) || (strcmp(ldOp, "!=") == 0);
  bool regex = (strcmp(ldOp, "~=") == 0);

  if (regex == true)   // the whole right-hand side is the pattern
    return atomTranslate(outP, s, end, param);

  const char* e = valueEnd(s, end);

  if (atomTranslate(outP, s, e, param) == false)
    return false;

  if (e == end)
    return true;

  if (list == false)
    return qError(param, "only == and != take a list or a range", e);

  if (*e == '.')   // a range
  {
    outMem(outP, "..", 2);
    s = e + 2;
    e = valueEnd(s, end);
    if (e != end)
      return qError(param, "a range is min..max", e);
    return atomTranslate(outP, s, e, param);
  }

  while (e < end)   // a list
  {
    outChar(outP, ',');
    s = e + 1;
    e = valueEnd(s, end);
    if ((e < end) && (*e == '.'))
      return qError(param, "a list cannot hold a range", e);
    if (atomTranslate(outP, s, e, param) == false)
      return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// statementTranslate - one statement (s up to end): unary [!]path, or binary path op value
//
static bool statementTranslate(Out* outP, const char* s, const char* end, bool mq, const char* param)
{
  const char* pathStart = s;
  const char* ldOp      = NULL;
  int         opLen     = 0;
  bool        quoted    = false;

  if (s == end)
    return qError(param, "empty statement", s);

  for (const char* cP = s; cP < end; ++cP)
  {
    if (*cP == '\'')
      quoted = !quoted;
    else if ((quoted == false) && ((opLen = opAt(cP, &ldOp)) != 0))
    {
      if (pathTranslate(outP, pathStart, cP, mq, param) == false)
        return false;
      outMem(outP, ldOp, strlen(ldOp));
      return valueTranslate(outP, cP + opLen, end, ldOp, param);
    }
  }

  // unary
  if (*s == '!')
  {
    outChar(outP, '!');
    ++s;
  }

  return pathTranslate(outP, s, end, mq, param);
}



// -----------------------------------------------------------------------------
//
// v2QTranslate - an NGSIv2 q (or mq) as an NGSI-LD q, appended to outP
//
// The statements are AND'ed (';') in both. A ';' inside single quotes is part of a value.
//
static bool v2QTranslate(Out* outP, const char* v2q, bool mq)
{
  const char* param = (mq == true)? "mq" : "q";
  const char* s     = v2q;
  const char* end   = v2q + strlen(v2q);
  bool        quoted = false;
  const char* start = s;

  for (; s <= end; ++s)
  {
    if ((s < end) && (*s == '\''))
      quoted = !quoted;
    else if ((s == end) || ((quoted == false) && (*s == ';')))
    {
      if (start != v2q)
        outChar(outP, ';');
      if (statementTranslate(outP, start, s, mq, param) == false)
        return false;
      start = s + 1;
    }
  }

  if (quoted == true)
    return qError(param, "unterminated quote", v2q);

  return true;
}



// -----------------------------------------------------------------------------
//
// v2QSet - the query's q from NGSIv2's q and mq, or NGSI-LD's q as is
//
// NGSILD-Features: q - the param hook gave q to the broker (parsed, and expanded by the pre-service hook); mq is
// NGSIv2's and NGSI-LD's q covers sub-attributes: 400.
// Otherwise q and mq are NGSIv2's: translated to one NGSI-LD q ("(q);(mq)"), parsed and expanded here.
//
bool v2QSet(void)
{
  if (v2FeatureOn("q") == true)
  {
    if (corNgsild.mq != NULL)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "mq is NGSIv2's - with NGSILD-Features: q, NGSI-LD's q selects on sub-attributes (attr.metadata)");
      return false;
    }

    return true;
  }

  const char* q  = ((corNgsild.q  != NULL) && (corNgsild.q[0]  != 0))? corNgsild.q  : NULL;
  const char* mq = ((corNgsild.mq != NULL) && (corNgsild.mq[0] != 0))? corNgsild.mq : NULL;

  corNgsild.q     = NULL;
  corNgsild.qExpr = NULL;

  if ((q == NULL) && (mq == NULL))
    return true;

  int qLen  = (q  != NULL)? strlen(q)  : 0;
  int mqLen = (mq != NULL)? strlen(mq) : 0;
  Out out   = { corAlloc(corRest.kallocP, 4 * (qLen + mqLen) + 16), 0 };

  if ((q != NULL) && (mq != NULL))
    outChar(&out, '(');

  if ((q != NULL) && (v2QTranslate(&out, q, false) == false))
    return false;

  if ((q != NULL) && (mq != NULL))
    outMem(&out, ");(", 3);

  if ((mq != NULL) && (v2QTranslate(&out, mq, true) == false))
    return false;

  if ((q != NULL) && (mq != NULL))
    outChar(&out, ')');

  out.buf[out.ix] = 0;

  corNgsild.q     = out.buf;
  corNgsild.qExpr = ldQParse(corNgsild.q, corRest.kallocP);

  return (corNgsild.qExpr != NULL) && ldExpandParamsQ(corRest.kallocP);
}
