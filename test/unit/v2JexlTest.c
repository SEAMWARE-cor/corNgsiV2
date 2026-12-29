//
// FILE            v2JexlTest.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// v2JexlEval: an expression, and its value as JSON - "undefined" for NULL (an identifier the context has not)
//
#include <stdio.h>                                       // snprintf
#include <stdlib.h>                                      // malloc, free
#include <string.h>                                      // strlen, strcmp, memset
#include <time.h>                                        // time

#include "corAlloc/CorAlloc.h"                           // CorAlloc
#include "corAlloc/corAlloc.h"                           // corAlloc
#include "corAlloc/corAllocBufferInit.h"                 // corAllocBufferInit
#include "corAlloc/corAllocStrdup.h"                     // corAllocStrdup
#include "corBase/corUnitTest.h"                         // COR_TEST, COR_CHECK*
#include "corJson/CorJson.h"                             // CorJson
#include "corJson/corJsonCreate.h"                       // corJsonCreate
#include "corJson/corJsonParse.h"                        // corJsonParse
#include "corJson/corJsonRender.h"                       // corJsonFastRender
#include "corJson/corJsonRenderSize.h"                   // corJsonFastRenderSize
#include "corTree/CorNode.h"                             // CorNode
#include "corTree/corTreeLookup.h"                       // corTreeLookup

#include "v2Jexl.h"                                      // v2JexlEval

#include "broker.h"                                      // brokerRequest, brokerTree



// -----------------------------------------------------------------------------
//
// The context: speed, name, ... - what an entity's attributes are for a notification's macros
//
static const char* contextJson =
  "{ \"i\": 7, \"f\": 2.5, \"zero\": 0, \"s\": \"Hello\", \"empty\": \"\", \"u\": \"\xc3\xa5\xc3\xa4o\", \"t\": true, \"no\": false, \"nil\": null, "
  "  \"a\": [ 3, 1, 2 ], \"none\": [], \"names\": [ \"b\", \"a\" ], \"mixed\": [ 1, \"x\" ], \"o\": { \"x\": 1, \"y\": { \"z\": \"deep\" }, \"b c\": 2 }, "
  "  \"$d_1\": 5, \"\xc3\xb1\": 6, \"in1\": 9 }";

static CorAlloc  alloc;
static CorNode*  contextP = NULL;


static CorNode* lookup(void* lookupCtx, const char* name)
{
  COR_CHECK(lookupCtx == &alloc);
  return corTreeLookup(contextP, name);
}


static void contextSetup(void)
{
  static CorJson corJson;

  corAllocBufferInit(&alloc, NULL, 0, 64 * 1024, NULL, "jexl test");
  contextP = corJsonParse(corJsonCreate(&corJson, &alloc), corAllocStrdup(&alloc, contextJson));
  COR_CHECK(contextP != NULL);
}


static const char* evalN(const char* expr, int len)
{
  if (contextP == NULL)
    contextSetup();

  CorNode* valueP = v2JexlEval(expr, len, lookup, &alloc, &alloc);

  if (valueP == NULL)
    return "undefined";

  char* json = corAlloc(&alloc, corJsonFastRenderSize(valueP) + 1);

  corJsonFastRender(valueP, json);
  return json;
}


typedef struct Case
{
  const char* expr;
  const char* value;
} Case;


static void casesCheck(const Case* caseV, int cases)
{
  for (int ix = 0; ix < cases; ix++)
  {
    const char* value = evalN(caseV[ix].expr, strlen(caseV[ix].expr));

    if (strcmp(value, caseV[ix].value) != 0)
      printf("  %s\n", caseV[ix].expr);
    COR_CHECK_STR(value, caseV[ix].value);
  }
}

#define CASES(...)  do { static const Case caseV[] = { __VA_ARGS__ }; casesCheck(caseV, sizeof(caseV) / sizeof(caseV[0])); } while (0)



COR_TEST(literals)
{
  CASES({ "12", "12" }, { "1.5", "1.5" }, { ".5", "0.5" }, { "5.0", "5" }, { "9007199254740991", "9007199254740991" }, { "'a'", "\"a\"" },
        { "\"a\"", "\"a\"" }, { "true", "true" }, { "false", "false" }, { "null", "null" }, { "[]", "[]" }, { "[ 1, 'b', [ 2 ] ]", "[1,\"b\",[2]]" },
        { "{}", "{}" }, { "{ a: 1, \"b c\": 2, 'd': { e: null } }", "{\"a\":1,\"b c\":2,\"d\":{\"e\":null}}" }, { "[ missing ]", "[null]" },
        { "\t12\r\n ", "12" });
}


COR_TEST(stringEscapes)
{
  CASES({ "'it\\'s'", "\"it's\"" }, { "\"a\\\"b\"", "\"a\\\"b\"" }, { "'a\\\\b'", "\"a\\\\b\"" }, { "'a\\nb'", "\"a\\\\nb\"" }, { "'\"'", "\"\\\"\"" });
}


COR_TEST(identifiersAndMembers)
{
  CASES({ "i", "7" }, { "$d_1", "5" }, { "\xc3\xb1", "6" }, { "missing", "undefined" }, { "o.x", "1" }, { "o.y.z", "\"deep\"" }, { "o['b c']", "2" },
        { "o . y [ 'z' ]", "\"deep\"" }, { "o.missing", "undefined" }, { "missing.x", "undefined" }, { "a[0]", "3" }, { "a[3]", "undefined" },
        { "a[0.5]", "undefined" }, { "a[0-1]", "undefined" }, { "a['x']", "undefined" }, { "a[missing]", "undefined" }, { "i[0]", "undefined" },
        { "s[1]", "\"e\"" }, { "u[1]", "\"\xc3\xa4\"" }, { "s[5]", "undefined" }, { "s[1.5]", "undefined" }, { "[ 1, 2 ][1]", "2" }, { "{ a: 4 }.a", "4" });
}


COR_TEST(anIndexOverAnInt)
{
  CASES({ "a[4294967296]", "undefined" }, { "s[4294967296]", "undefined" }, { "a[10000000000000000000000]", "undefined" }, { "s[3000000000]", "undefined" },
        { "a[3000000000]", "undefined" });
}


COR_TEST(unaryOperators)
{
  CASES({ "!t", "false" }, { "!zero", "true" }, { "!!s", "true" }, { "!empty", "true" }, { "!nil", "true" }, { "!missing", "true" }, { "!a", "false" },
        { "!f", "false" }, { "-i", "-7" }, { "--i", "7" }, { "- f", "-2.5" }, { "-s", "null" }, { "-missing", "null" }, { "3 - -2", "5" }, { "-i|toString", "null" });
}


COR_TEST(arithmetic)
{
  CASES({ "1 + 2 * 3", "7" }, { "(1 + 2) * 3", "9" }, { "7 // 2", "3" }, { "0 - 7 // 2", "-3" }, { "7 / 2", "3.5" }, { "7 % 4", "3" }, { "2 ^ 10", "1024" },
        { "2 * 3 ^ 2", "18" }, { "10 - 3 - 2", "5" }, { "0.1 + 0.2", "0.3" }, { "i * f", "17.5" }, { "1 / 0", "null" }, { "1 % 0", "null" },
        { "10 ^ 400", "null" }, { "t + 1", "null" }, { "s - 1", "null" }, { "1 - s", "null" }, { "a * 2", "null" }, { "missing + 1", "null" }, { "1 + missing", "null" });
}


COR_TEST(textConcatenation)
{
  CASES({ "s + ' ' + i", "\"Hello 7\"" }, { "i + s", "\"7Hello\"" }, { "s + f", "\"Hello2.5\"" }, { "s + 0.1", "\"Hello0.1\"" }, { "'' + 1 / 3", "\"0.3333333333333333\"" },
        { "'' + (0.1 + 0.2)", "\"0.30000000000000004\"" }, { "s + t", "\"Hellotrue\"" }, { "s + nil", "\"Hellonull\"" }, { "'' + a", "\"[3,1,2]\"" },
        { "'' + { a: 'b' }", "\"{\\\"a\\\":\\\"b\\\"}\"" });
}


COR_TEST(comparisons)
{
  CASES({ "i == 7", "true" }, { "i == 7.0", "true" }, { "f == 2.5", "true" }, { "i == '7'", "false" }, { "s == 'Hello'", "true" }, { "t == true", "true" },
        { "t == no", "false" }, { "nil == null", "true" }, { "nil == no", "false" }, { "a == [ 3, 1, 2 ]", "true" }, { "a == [ 1, 2, 3 ]", "false" },
        { "o.y == { z: 'deep' }", "true" }, { "i != 7", "false" }, { "missing != null", "false" }, { "null != missing", "false" }, { "s != null", "true" },
        { "missing == null", "null" }, { "1 < 2", "true" }, { "2 < 1", "false" }, { "2 <= 2", "true" }, { "3 > 2", "true" }, { "2 >= 3", "false" }, { "2 >= 2", "true" },
        { "'a' < 'b'", "true" }, { "'b' <= 'a'", "false" }, { "'b' > 'a'", "true" }, { "'a' >= 'a'", "true" }, { "1 < 'a'", "null" }, { "t < 1", "null" });
}


COR_TEST(inAnArrayOrAText)
{
  CASES({ "1 in a", "true" }, { "4 in a", "false" }, { "'ell' in s", "true" }, { "'x' in s", "false" }, { "1 in s", "null" }, { "'x' in o", "null" }, { "in1", "9" },
        { "1 in[ 1 ]", "true" }, { "1 in", "null" }, { "1 in1", "null" });
}


COR_TEST(logicAsInJavaScript)
{
  CASES({ "s || 1", "\"Hello\"" }, { "empty || 1", "1" }, { "missing || 'd'", "\"d\"" }, { "nil || no", "false" }, { "s && 1", "1" }, { "empty && 1", "\"\"" },
        { "missing && 1", "undefined" }, { "1 || (missing + 1)", "1" }, { "0 && (missing + 1)", "0" }, { "0 || (missing + 1)", "null" }, { "1 && (missing + 1)", "null" },
        { "1 || 2 && 0", "0" }, { "t && i > 5 || no", "true" });
}


COR_TEST(ternary)
{
  CASES({ "t ? 1 : 2", "1" }, { "no ? 1 : 2", "2" }, { "no ? 1 : nil ? 2 : 3", "3" }, { "t ? 1 : missing + 1", "1" }, { "no ? missing + 1 : 2", "2" },
        { "t ? missing + 1 : 2", "null" }, { "no ? 1 : missing + 1", "null" }, { "missing ? 1 : 2", "2" }, { "missing != null ? 1 : 0", "0" }, { "f ? 'y' : 'n'", "\"y\"" });
}


COR_TEST(whatIsNoExpression)
{
  CASES({ "", "null" }, { "  ", "null" }, { "(1", "null" }, { "1)", "null" }, { "1 2", "null" }, { "'a", "null" }, { "\"a\\\"", "null" }, { "1.2.3", "null" }, { "[ 1", "null" },
        { "[ 1, ]", "null" }, { "[ , ]", "null" }, { "{ a: 1", "null" }, { "{ a: }", "null" }, { "{ a }", "null" }, { "{ 1: 2 }", "null" }, { "{ 'a: 1 }", "null" }, { "o.", "null" },
        { "o.1", "null" }, { "o['x'", "null" }, { "o[", "null" }, { "s|", "null" }, { "s|1", "null" }, { "s|split(", "null" }, { "s|split('a'", "null" }, { "s|split('a',)", "null" },
        { "t ? 1", "null" }, { "t ? : 2", "null" }, { "t ? 1 : ", "null" }, { "t ? 1 : (", "null" }, { "1 +", "null" }, { "1 + * 2", "null" }, { "#", "null" }, { "@a", "null" }, { "s|len(1,2,3,4,5,6,7,8,9)", "null" });

  COR_CHECK_STR(evalN("12", 1), "1");                    // len: the expression is not terminated by a zero
  COR_CHECK_STR(evalN("i|len", 1), "7");
}


COR_TEST(unknownTransformation)
{
  CASES({ "s|nosuch", "null" }, { "s|nosuch(1)", "null" }, { "t ? 1 : s|nosuch", "1" }, { "s|Len", "null" });
}


COR_TEST(textTransformations)
{
  CASES({ "s|uppercase", "\"HELLO\"" }, { "s|lowercase", "\"hello\"" }, { "'a1Z['|uppercase", "\"A1Z[\"" }, { "i|uppercase", "null" }, { "i|lowercase", "null" },
        { "'a,b,,c'|split(',')", "[\"a\",\"b\",\"\",\"c\"]" }, { "u|split('')", "[\"\xc3\xa5\",\"\xc3\xa4\",\"o\"]" }, { "''|split(',')", "[\"\"]" }, { "s|split", "null" },
        { "s|split(1)", "null" }, { "i|split(',')", "null" }, { "s|indexOf('l')", "2" }, { "u|indexOf('o')", "2" }, { "s|indexOf('x')", "null" }, { "s|indexOf(1)", "null" },
        { "s|indexOf", "null" }, { "i|indexOf('1')", "null" }, { "s|len", "5" }, { "u|len", "3" }, { "a|len", "3" }, { "none|len", "0" }, { "i|len", "null" }, { "missing|len", "null" },
        { "' \t a b \n'|trim", "\"a b\"" }, { "'   '|trim", "\"\"" }, { "i|trim", "null" }, { "s|substring(1,3)", "\"el\"" }, { "u|substring(1,3)", "\"\xc3\xa4o\"" }, { "s|substring(2,2)", "\"\"" },
        { "s|substring(0,6)", "null" }, { "s|substring(3,1)", "null" }, { "s|substring(0-1,1)", "null" }, { "s|substring(1)", "null" }, { "s|substring('a',1)", "null" }, { "i|substring(0,1)", "null" },
        { "s|includes('ell')", "true" }, { "s|includes('x')", "false" }, { "a|includes(2)", "true" }, { "a|includes(5)", "false" }, { "names|includes('a')", "true" }, { "i|includes(1)", "null" },
        { "s|includes(1)", "null" }, { "s|includes", "null" }, { "s|includes(missing)", "null" });
}


COR_TEST(replaceStr)
{
  CASES({ "'a-b-c'|replaceStr('-','+++')", "\"a+++b+++c\"" }, { "'a-b-c'|replaceStr('-','')", "\"abc\"" }, { "'aaa'|replaceStr('aa','b')", "\"ba\"" }, { "s|replaceStr('x','y')", "\"Hello\"" },
        { "s|replaceStr('','y')", "\"Hello\"" }, { "s|replaceStr('l')", "null" }, { "s|replaceStr(1,'y')", "null" }, { "s|replaceStr('l',1)", "null" }, { "i|replaceStr('l','m')", "null" });
}


COR_TEST(regularExpressions)
{
  CASES({ "'a1b22'|replaceRegex('\\d+','#')", "\"a#b#\"" }, { "'a1 b2'|replaceRegex('\\s','')", "\"a1b2\"" }, { "'a_1-'|replaceRegex('\\w','.')", "\"...-\"" }, { "'a_1-'|replaceRegex('\\W','.')", "\"a_1.\"" },
        { "'a1'|replaceRegex('\\D','.')", "\".1\"" }, { "'a b'|replaceRegex('\\S','.')", "\". .\"" }, { "'a.b'|replaceRegex('\\.','-')", "\"a-b\"" }, { "'a1_ '|replaceRegex('[\\d\\s]','.')", "\"a._.\"" },
        { "'a-b'|replaceRegex('[\\w]','.')", "\".-.\"" }, { "'a.b'|replaceRegex('[\\.]','-')", "\"a-b\"" }, { "'a1'|replaceRegex('[\\D]','.')", "null" }, { "'a1'|replaceRegex('[\\W]','.')", "null" },
        { "'a1'|replaceRegex('[\\S]','.')", "null" }, { "'x]y'|replaceRegex('[]x]','.')", "\"..y\"" }, { "'x]y'|replaceRegex('[^]x]','.')", "\"x].\"" }, { "'aXb'|replaceRegex('[^a-z]','')", "\"ab\"" },
        { "'abab'|replaceRegex('^a','X')", "\"Xbab\"" }, { "'abc'|replaceRegex('x*','-')", "\"-a-b-c\"" }, { "'a\tb\nc'|replaceRegex('\\t','T')", "\"aTb\\nc\"" }, { "'a\tb\nc'|replaceRegex('\\n','N')", "\"a\\tbNc\"" },
        { "s|replaceRegex('(','x')", "null" }, { "s|replaceRegex('l')", "null" }, { "s|replaceRegex(1,'x')", "null" }, { "s|replaceRegex('l',1)", "null" }, { "i|replaceRegex('l','x')", "null" },
        { "'a1b22'|matchRegex('\\d+')", "[\"1\",\"22\"]" }, { "s|matchRegex('x')", "[]" }, { "'aab'|matchRegex('a*')", "[\"aa\"]" }, { "'aba'|matchRegex('^a')", "[\"a\"]" }, { "s|matchRegex('(')", "null" },
        { "s|matchRegex(1)", "null" }, { "s|matchRegex", "null" }, { "i|matchRegex('1')", "null" });
}


COR_TEST(numberTransformations)
{
  CASES({ "'12.7'|parseInt", "12" }, { "' 12abc'|parseInt", "12" }, { "'-3'|parseInt", "-3" }, { "'abc'|parseInt", "null" }, { "''|parseInt", "null" }, { "12.7|parseInt", "12" }, { "(0-12.7)|parseInt", "-12" },
        { "t|parseInt", "null" }, { "'1.5x'|parseFloat", "1.5" }, { "f|parseFloat", "2.5" }, { "'x'|parseFloat", "null" }, { "'inf'|parseFloat", "null" }, { "'nan'|parseFloat", "null" }, { "t|parseFloat", "null" },
        { "1.5|floor", "1" }, { "(0-1.5)|floor", "-2" }, { "1.2|ceil", "2" }, { "2.5|round", "3" }, { "(0-2.5)|round", "-2" }, { "s|round", "null" }, { "1|log", "0" }, { "1000|log10", "3" }, { "8|log2", "3" },
        { "16|sqrt", "4" }, { "0|log", "null" }, { "(0-1)|sqrt", "null" }, { "1.256|toFixed(2)", "1.26" }, { "2|toFixed(2)", "2" }, { "1.5|toFixed(0)", "2" }, { "(10 ^ 100)|toFixed(1)", "1e+100" }, { "((0-1) * 10 ^ 300)|toFixed(20)", "-1e+300" }, { "1.5|toFixed(21)", "null" }, { "1.5|toFixed(0-1)", "null" },
        { "1.5|toFixed", "null" }, { "1.5|toFixed('a')", "null" }, { "s|toFixed(1)", "null" }, { "'12'|isNaN", "false" }, { "' 1.5 '|isNaN", "false" }, { "'\t1\t'|isNaN", "false" }, { "'x'|isNaN", "true" },
        { "'1x'|isNaN", "true" }, { "''|isNaN", "true" }, { "'  '|isNaN", "true" }, { "i|isNaN", "false" }, { "a|isNaN", "true" }, { "missing|isNaN", "true" });
}


COR_TEST(typesAndJson)
{
  CASES({ "s|typeOf", "\"String\"" }, { "i|typeOf", "\"Number\"" }, { "f|typeOf", "\"Number\"" }, { "t|typeOf", "\"Boolean\"" }, { "o|typeOf", "\"Object\"" }, { "a|typeOf", "\"Array\"" }, { "nil|typeOf", "\"Null\"" },
        { "missing|typeOf", "\"Null\"" }, { "i|toString", "\"7\"" }, { "s|toString", "\"Hello\"" }, { "a|toString", "\"[3,1,2]\"" }, { "missing|toString", "null" }, { "'[1,{\"a\":2}]'|toJson", "[1,{\"a\":2}]" },
        { "'[1'|toJson", "null" }, { "''|toJson", "null" }, { "i|toJson", "null" }, { "o|keys", "[\"x\",\"y\",\"b c\"]" }, { "o|values", "[1,{\"z\":\"deep\"},2]" }, { "{}|keys", "[]" }, { "a|keys", "null" },
        { "missing|values", "null" });
}


COR_TEST(mappers)
{
  CASES({ "'b'|mapper(['a','b'],[1,2])", "2" }, { "'c'|mapper(['a','b'],[1,2])", "null" }, { "'b'|mapper(['a','b'],[1])", "null" }, { "1|mapper(['a'],[1])", "null" }, { "'a'|mapper([1],[1])", "null" },
        { "'a'|mapper('a',[1])", "null" }, { "'a'|mapper(['a'],1)", "null" }, { "'a'|mapper(['a'])", "null" }, { "'a'|mapper(missing,['a'])", "null" }, { "'a'|mapper(['a'],missing)", "null" },
        { "2|nMapper([1,2],['one','two'])", "\"two\"" }, { "2.4|nMapper([1,2],['one','two'])", "\"two\"" }, { "3|nMapper([1,2],['one','two'])", "null" }, { "'2'|nMapper([1,2],['one','two'])", "null" },
        { "1|nMapper(['a'],[1])", "null" }, { "5|thMapper([10,20],['low','mid','high'])", "\"low\"" }, { "10|thMapper([10,20],['low','mid','high'])", "\"mid\"" }, { "25|thMapper([10,20],['low','mid','high'])", "\"high\"" },
        { "25|thMapper([10,20],['low','mid'])", "null" }, { "s|thMapper([10],[1,2])", "null" });
}


COR_TEST(arrays)
{
  CASES({ "a|arrSum", "6" }, { "a|arrAvg", "2" }, { "a|arrMax", "3" }, { "a|arrMin", "1" }, { "a|arrMed", "2" }, { "[ 4, 1, 3, 2 ]|arrMed", "2.5" }, { "a|arrSort", "[1,2,3]" }, { "names|arrSort", "[\"a\",\"b\"]" },
        { "none|arrSort", "[]" }, { "none|arrSum", "null" }, { "mixed|arrSum", "null" }, { "mixed|arrSort", "null" }, { "[ 'x', 1 ]|arrSort", "null" }, { "s|arrSum", "null" }, { "missing|arrSort", "null" },
        { "[ 2, 2 ]|arrSort", "[2,2]" }, { "mixed|arrReverse", "[\"x\",1]" }, { "none|arrReverse", "[]" }, { "s|arrReverse", "null" }, { "a", "[3,1,2]" });
}


COR_TEST(times)
{
  CASES({ "0|toIsoString", "\"1970-01-01T00:00:00+00:00\"" }, { "1735689600.7|toIsoString", "\"2025-01-01T00:00:00+00:00\"" }, { "s|toIsoString", "null" }, { "10 ^ 30|toIsoString", "null" }, { "(10 ^ 18)|toIsoString", "null" },
        { "'2025-01-01'|getTime", "1735689600" }, { "'2025-01-01T00:00:00Z'|getTime", "1735689600" }, { "'2025-01-01 00:00:10'|getTime", "1735689610" }, { "'2025-01-01T00:00:00.5Z'|getTime", "1735689600.5" },
        { "'2025-01-01T01:00:00+01:00'|getTime", "1735689600" }, { "'2024-12-31T22:30:00-0130'|getTime", "1735689600" }, { "'2025-01-01T00:00:00+'|getTime", "null" }, { "'2025-01-01T10'|getTime", "null" },
        { "'2025-01-01T00:00:00Zx'|getTime", "null" }, { "'2025-01'|getTime", "null" }, { "'x'|getTime", "null" }, { "i|getTime", "null" }, { "s|now", "null" });

  time_t    before = time(NULL);
  long long now    = atoll(evalN("0|now", 5));

  COR_CHECK((now >= before) && (now <= before + 5));
  COR_CHECK_STR(evalN("(3600|now) - (0|now) >= 3600", 28), "true");
}


COR_TEST(aDateThatIsNone)
{
  CASES({ "'2025-13-01'|getTime", "null" }, { "'2025-02-30'|getTime", "null" }, { "'2025-00-10'|getTime", "null" }, { "'2025-01-01T25:00:00Z'|getTime", "null" }, { "'2025-01-01T00:61:00Z'|getTime", "null" },
        { "'2024-02-29'|getTime", "1709164800" }, { "'2025-02-29'|getTime", "null" });
}


//
// An expression nested deeper than any stack: refused, not followed
//
COR_TEST(nestedWithoutEnd)
{
  static const char* startV[] = { "(", "[", "!", "-", "a[", "{a:", "1?", "1^", "s|len(" };
  int                repeat   = 200000;

  for (int ix = 0; ix < (int) (sizeof(startV) / sizeof(startV[0])); ix++)
  {
    int   len  = strlen(startV[ix]);
    char* expr = (char*) malloc(repeat * len + 1);

    for (int jx = 0; jx < repeat; jx++)
      memcpy(&expr[jx * len], startV[ix], len);
    expr[repeat * len] = 0;

    COR_CHECK_STR(evalN(expr, repeat * len), "null");
    free(expr);
  }

  CASES({ "((((((((((((((((((((((((((((((1))))))))))))))))))))))))))))))", "1" }, { "no?1:no?2:no?3:no?4:no?5:no?6:no?7:no?8:no?9:10", "10" });
}


//
// Regular expressions that the C library would compile with more stack or memory than there is: refused; a value, a pattern and a
// replacement that make a text over 16 MiB too
//
COR_TEST(regularExpressionsThatGrow)
{
  char expr[1000];
  char open[102];
  char close[102];

  for (int levels = 100; levels <= 101; levels++)
  {
    memset(open, '(', levels);
    memset(close, ')', levels);
    open[levels] = close[levels] = 0;
    sprintf(expr, "'xay'|replaceRegex('%sa%s','b')", open, close);
    COR_CHECK_STR(evalN(expr, strlen(expr)), (levels == 100) ? "\"xby\"" : "null");
  }

  CASES({ "'aab'|replaceRegex('(a{255}){255}','b')", "null" }, { "'aab'|replaceRegex('a{255}{255}','b')", "null" }, { "'aab'|replaceRegex('((a{1,99}){1,99}){9}','b')", "null" },
        { "'aab'|replaceRegex('a{1,200}','c')", "\"cb\"" }, { "'aab'|replaceRegex('[(((]|a{2}','c')", "\"cb\"" }, { "'a]b'|replaceRegex('[]({]','c')", "\"acb\"" });
}


COR_TEST(textsThatGrow)
{
  int   size = 100000;
  char* expr = (char*) malloc(4 * size);
  int   len;

  for (int regex = 0; regex < 2; regex++)                                 // 'aaa...'|replaceStr('a','aaaa...'): 100000 x 1000
  {
    memset(expr, 'a', size + 1);
    expr[0] = '\'';
    len     = size + 1;
    len    += sprintf(&expr[len], "'|%s('a','", (regex == 1) ? "replaceRegex" : "replaceStr");
    memset(&expr[len], 'a', 1000);
    len    += 1000;
    len    += sprintf(&expr[len], "')");
    COR_CHECK_STR(evalN(expr, len), "null");
  }
  free(expr);
}


COR_TEST(valuesThatNest)
{
  char value[402];

  brokerRequest(NULL);
  memset(value, '[', 99);
  memset(&value[99], ']', 99);
  value[198] = 0;

  CorNode* treeP = brokerTree(value);
  COR_CHECK(v2DeeperThan(treeP, 98) == true);
  COR_CHECK(v2DeeperThan(treeP, 99) == false);
}
