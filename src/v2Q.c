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

#include "v2Builtins.h"                                 // v2AttrsHook, v2MetadataHook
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
// options is NGSIv2's (v2Options.c). attrs is NGSI-LD's pick, with the builtin attributes (v2Builtins.c); metadata
// is NGSIv2's only. orderBy is kept as sent: v2OrderBySet builds NGSI-LD's from it in the routine (geo:distance
// needs the geo-query).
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
  else if (strcmp(name, "attrs") == 0)       // a projection: NGSI-LD's pick
    v2AttrsHook(value);
  else if (strcmp(name, "metadata") == 0)    // NGSIv2's
    v2MetadataHook(value);
  else if (strcmp(name, "orderBy") == 0)     // NGSIv2's: v2OrderBySet
    corNgsild.orderBy = (char*) value;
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
// A byte of a multi-byte UTF-8 character is let through: NGSI-LD's names are Unicode letters, digits and '_'.
//
static bool nameCharOk(char c)
{
  return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '_') || (c == '-') || ((unsigned char) c >= 0x80);
}



// -----------------------------------------------------------------------------
//
// memberOut - a member name of the path into the value, as NGSI-LD's q carries it
//
// A compound value's member names are free text: any character q would read as syntax ('.', '[', an operator, ...)
// travels %XX-encoded - NGSI-LD's q decodes each member of the value path.
//
static void memberOut(Out* outP, const char* start, const char* stop)
{
  static const char hex[] = "0123456789ABCDEF";

  for (const char* cP = start; cP < stop; ++cP)
  {
    if (nameCharOk(*cP) == true)
      outChar(outP, *cP);
    else
    {
      unsigned char c = (unsigned char) *cP;

      outChar(outP, '%');
      outChar(outP, hex[c >> 4]);
      outChar(outP, hex[c & 0xF]);
    }
  }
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
// builtinMember - the NGSI-LD member of an NGSIv2 builtin attribute (q) or builtin metadata (mq); NULL: none
//
// q:  dateCreated, dateModified, dateExpires  ->  the entity's createdAt, modifiedAt, expiresAt
// mq: attr.dateCreated, attr.dateModified     ->  the attribute's createdAt, modifiedAt
//
static const char* builtinMember(const char* name, int len, bool mq)
{
  if ((len == 11) && (strncmp(name, "dateCreated",  11) == 0))              return "createdAt";
  if ((len == 12) && (strncmp(name, "dateModified", 12) == 0))              return "modifiedAt";
  if ((len == 11) && (strncmp(name, "dateExpires",  11) == 0) && (mq == false))  return "expiresAt";

  return NULL;
}



// -----------------------------------------------------------------------------
//
// pathTranslate - an NGSIv2 attribute path, s up to end, as NGSI-LD's
//
// q:  attr.a.b       ->  attr[a.b]            (a path into the attribute's value)
// mq: attr.md.a.b    ->  attr.md[a.b]         (the metadata is a sub-attribute)
//
// NGSI-LD's q has ONE bracket, the members inside it dotted (TS 104 175 clause 7, ValuePath).
// A builtin attribute (q) or builtin metadata (mq) is the NGSI-LD member it shows: builtinMember.
//
// A token may be single-quoted to hold a dot ('a.b'.c). Inside the value it is a member name, and any character
// travels: memberOut. As an attribute or metadata name it is a 400: an NGSI-LD name is letters, digits and '_'
// (TS 104 175 5.2.2.3) - such an attribute is renamed when the database is migrated.
//
static bool pathTranslate(Out* outP, const char* s, const char* end, bool mq, const char* param, bool* timeP)
{
  const char* path    = s;
  int         tokenNo = 0;
  int         names   = (mq == true)? 2 : 1;   // the tokens that are names: attr (q), attr.md (mq); then the value path
  bool        time    = false;   // the last name is a time: a builtin attribute or metadata, or observedAt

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

    for (const char* cP = start; (tokenNo < names) && (cP < stop); ++cP)
    {
      if (nameCharOk(*cP) == false)
        return qError(param, "an attribute or metadata name has a character an NGSI-LD name cannot hold", start);
    }

    const char* member = ((tokenNo == 0) && (mq == false)) || ((tokenNo == 1) && (mq == true)) ? builtinMember(start, stop - start, mq) : NULL;

    if (member != NULL)
    {
      start = member;
      stop  = member + strlen(member);
    }

    time = (member != NULL) || ((tokenNo == 1) && (mq == true) && (stop - start == 10) && (strncmp(start, "observedAt", 10) == 0));

    if (tokenNo == 0)
      outMem(outP, start, stop - start);
    else if ((tokenNo == 1) && (mq == true))
    {
      outChar(outP, '.');
      outMem(outP, start, stop - start);
    }
    else
    {
      outChar(outP, (tokenNo == names)? '[' : '.');
      memberOut(outP, start, stop);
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

  if (tokenNo > names)
    outChar(outP, ']');

  if (timeP != NULL)
    *timeP = time && (tokenNo == ((mq == true) ? 2 : 1));   // the time itself, not a path into it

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
// dateStarts - does s..end start with an ISO 8601 date, YYYY-MM-DD?
//
static bool dateStarts(const char* s, const char* end)
{
  if (end - s < 10)
    return false;

  for (int ix = 0; ix < 10; ix++)
  {
    if ((ix == 4) || (ix == 7))
    {
      if (s[ix] != '-')
        return false;
    }
    else if ((s[ix] < '0') || (s[ix] > '9'))
      return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// atomTranslate - one NGSIv2 value (s up to end) as an NGSI-LD one
//
// 'text'          a string: "text"
// a number        a number
// true, false     a boolean
// a date          YYYY-MM-DD[Thh:mm:ss...] compared with a time (time: a builtin attribute or metadata, observedAt):
//                 a date, unquoted as NGSI-LD's q takes it; with anything else a string, as NGSIv2's value is
// anything else   a string: "anything else" - NGSI-LD's q has strings only double-quoted
//
static bool atomTranslate(Out* outP, const char* s, const char* end, bool time, const char* param)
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
  else if ((time == true) && (dateStarts(s, end) == true))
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
static bool valueTranslate(Out* outP, const char* s, const char* end, const char* ldOp, bool time, const char* param)
{
  bool list = (strcmp(ldOp, "==") == 0) || (strcmp(ldOp, "!=") == 0);
  bool regex = (strcmp(ldOp, "~=") == 0);

  if (regex == true)   // the whole right-hand side is the pattern
    return atomTranslate(outP, s, end, time, param);

  const char* e = valueEnd(s, end);

  if (atomTranslate(outP, s, e, time, param) == false)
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
    return atomTranslate(outP, s, e, time, param);
  }

  while (e < end)   // a list
  {
    outChar(outP, ',');
    s = e + 1;
    e = valueEnd(s, end);
    if ((e < end) && (*e == '.'))
      return qError(param, "a list cannot hold a range", e);
    if (atomTranslate(outP, s, e, time, param) == false)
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
      bool time = false;

      if (pathTranslate(outP, pathStart, cP, mq, param, &time) == false)
        return false;
      outMem(outP, ldOp, strlen(ldOp));
      return valueTranslate(outP, cP + opLen, end, ldOp, time, param);
    }
  }

  // unary
  if (*s == '!')
  {
    outChar(outP, '!');
    ++s;
  }

  return pathTranslate(outP, s, end, mq, param, NULL);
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
// v2QDefaultInstance - every attribute term of the q looks at the attribute's default instance only: NGSIv2 has no
// datasetId, an attribute is its default instance (LdQTerm::defaultInstance). Not the Scope - an entity member, no
// attribute (the service path's !scope).
//
void v2QDefaultInstance(LdQNode* nodeP)
{
  if (nodeP == NULL)
    return;

  if (nodeP->type == LdQTermNode)
  {
    const char* attr = nodeP->term.attr;

    if ((attr != NULL) && (strcmp(attr, "scope") != 0) && (strcmp(attr, "https://uri.etsi.org/ngsi-ld/scope") != 0))
      nodeP->term.defaultInstance = true;
  }
  else if (nodeP->type == LdQLinkedNode)
    v2QDefaultInstance(nodeP->linked.subQ);
  else
  {
    for (int ix = 0; ix < nodeP->group.count; ix++)
      v2QDefaultInstance(nodeP->group.childV[ix]);
  }
}



// -----------------------------------------------------------------------------
//
// unitCodeBoth - mq's attr.unitCode, in a parsed and expanded q: NGSI-LD's unitCode member, or the sub-attribute
//                https://uri.fiware.org/ns/v2#unitCode where NGSI-LD has none (v2UnitCodeToLd, v2EntityToLd.c) - which
//                a q cannot name (no '/' in a name): the term made "(term | the same on the sub-attribute)"; for
//                !attr.unitCode, "(... ; ...)": neither there
//
static void unitCodeBoth(LdQNode* nodeP)
{
  if (nodeP == NULL)
    return;

  if (nodeP->type == LdQLinkedNode)
  {
    unitCodeBoth(nodeP->linked.subQ);
    return;
  }

  if (nodeP->type != LdQTermNode)
  {
    for (int ix = 0; ix < nodeP->group.count; ix++)
      unitCodeBoth(nodeP->group.childV[ix]);
    return;
  }

  LdQTerm* termP = &nodeP->term;

  if ((termP->subPathN != 1) || (termP->memberLeaf == false) ||
      ((strcmp(termP->subPathV[0], "unitCode") != 0) && (strcmp(termP->subPathV[0], "https://uri.etsi.org/ngsi-ld/unitCode") != 0)))
    return;

  LdQNode* memberP = (LdQNode*) corAlloc(corRest.kallocP, sizeof(LdQNode));
  LdQNode* subP    = (LdQNode*) corAlloc(corRest.kallocP, sizeof(LdQNode));
  char**   pathV   = (char**)   corAlloc(corRest.kallocP, sizeof(char*));

  *memberP = *nodeP;
  *subP    = *nodeP;

  pathV[0]                = (char*) "https://uri.fiware.org/ns/v2#unitCode";
  subP->term.subPathV     = pathV;
  subP->term.memberLeaf   = false;

  LdQNode** childV = (LdQNode**) corAlloc(corRest.kallocP, 2 * sizeof(LdQNode*));

  childV[0] = memberP;
  childV[1] = subP;

  int depth = nodeP->linkedDepth;

  nodeP->type            = (termP->op == LdQNotExists) ? LdQAndNode : LdQOrNode;
  nodeP->group.childV    = childV;
  nodeP->group.count     = 2;
  nodeP->group.allocated = 2;
  nodeP->linkedDepth     = depth;
}



// -----------------------------------------------------------------------------
//
// v2QToLd - NGSIv2's q and mq (either NULL) as one NGSI-LD q, "(q);(mq)" when both, its names short; NULL: the 400
//
char* v2QToLd(const char* q, const char* mq)
{
  int qLen  = (q  != NULL)? strlen(q)  : 0;
  int mqLen = (mq != NULL)? strlen(mq) : 0;
  Out out   = { corAlloc(corRest.kallocP, 4 * (qLen + mqLen) + 16), 0 };

  if ((q != NULL) && (mq != NULL))
    outChar(&out, '(');

  if ((q != NULL) && (v2QTranslate(&out, q, false) == false))
    return NULL;

  if ((q != NULL) && (mq != NULL))
    outMem(&out, ");(", 3);

  if ((mq != NULL) && (v2QTranslate(&out, mq, true) == false))
    return NULL;

  if ((q != NULL) && (mq != NULL))
    outChar(&out, ')');

  out.buf[out.ix] = 0;

  return out.buf;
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

    v2QDefaultInstance(corNgsild.qExpr);
    return true;
  }

  const char* q  = ((corNgsild.q  != NULL) && (corNgsild.q[0]  != 0))? corNgsild.q  : NULL;
  const char* mq = ((corNgsild.mq != NULL) && (corNgsild.mq[0] != 0))? corNgsild.mq : NULL;

  corNgsild.q     = NULL;
  corNgsild.qExpr = NULL;

  if ((q == NULL) && (mq == NULL))
    return true;

  if ((corNgsild.q = v2QToLd(q, mq)) == NULL)
    return false;

  corNgsild.qExpr = ldQParse(corNgsild.q, corRest.kallocP);

  v2QDefaultInstance(corNgsild.qExpr);

  if ((corNgsild.qExpr == NULL) || (ldExpandParamsQ(corRest.kallocP) == false))
    return false;

  if (mq != NULL)
    unitCodeBoth(corNgsild.qExpr);

  return true;
}
