//
// FILE            v2QTest.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// v2QToLd: NGSIv2's q and mq as NGSI-LD's q; v2QDefaultInstance
//
#include "corBase/corUnitTest.h"                         // COR_TEST, COR_CHECK*
#include "corNgsild/ldQParse.h"                          // ldQParse
#include "corRest/corRest.h"                             // corRest

#include "v2Q.h"                                         // v2QToLd, v2QDefaultInstance

#include "broker.h"                                      // brokerRequest



// qToLd - NGSI-LD's q for the two; the error's text when there is none
static const char* qToLd(const char* q, const char* mq)
{
  brokerRequest(NULL);

  const char* ldQ = v2QToLd(q, mq);

  return (ldQ != NULL) ? ldQ : corRest.out.problemDetail;
}


COR_TEST(values)
{
  static const struct { const char* q; const char* ldQ; } caseV[] =
  {
    { "a",                              "a" },
    { "!a",                             "!a" },
    { "a==1",                           "a==1" },
    { "a:1",                            "a==1" },
    { "a==-1.5e3",                      "a==-1.5e3" },
    { "a>.5",                           "a>0.5" },
    { "a<+1.5",                         "a<1.5" },
    { "a==1.",                          "a==1" },
    { "a==007..+.1234567890123456",     "a==7..0.1234567890123456" },
    { "a==1-2",                         "a==\"1-2\"" },
    { "a==true;b!=false",               "a==true;b!=false" },
    { "a==truly",                       "a==\"truly\"" },
    { "a=='true'",                      "a==\"true\"" },
    { "a=='1;2,3..4'",                  "a==\"1;2,3..4\"" },
    { "a==1,two",                       "a==1,\"two\"" },
    { "a==1..2",                        "a==1..2" },
    { "a~=^x.*",                        "a~=\"^x.*\"" },
    { "a.b.'c d'>5",                    "a[b.c%20d]>5" },
    { "dateCreated>2026-01-01T00:00:00Z", "createdAt>2026-01-01T00:00:00Z" },
    { "dateModified<2026-01-01",        "modifiedAt<2026-01-01" },
    { "dateCreated>2026",               "createdAt>2026" },
    { "dateCreated>2026-01",            "createdAt>\"2026-01\"" },
    { "dateCreated>2026/01/01",         "createdAt>\"2026/01/01\"" },
    { "dateCreated>2026-0a-01",         "createdAt>\"2026-0a-01\"" },
    { "a>2026-01-01",                   "a>\"2026-01-01\"" }
  };

  for (int ix = 0; ix < (int) (sizeof(caseV) / sizeof(caseV[0])); ix++)
    COR_CHECK_STR(qToLd(caseV[ix].q, NULL), caseV[ix].ldQ);
}


COR_TEST(aLongNumber)
{
  COR_CHECK_STR(qToLd("a==10000000000000000000000000000000000000000000000000000000000000000000000", NULL),
                "a==10000000000000000000000000000000000000000000000000000000000000000000000");
}


COR_TEST(qAndMq)
{
  COR_CHECK_STR(qToLd("a", "b.m>1"), "(a);(b.m>1)");
  COR_CHECK_STR(qToLd(NULL, "b.m"),  "b.m");
}


COR_TEST(theDefaultInstanceOfEveryAttribute)
{
  brokerRequest(NULL);
  v2QDefaultInstance(NULL);

  LdQNode* nodeP = ldQParse("a==1;(b|!scope);isIn{name==\"x\"}", corRest.kallocP);

  COR_CHECK(nodeP != NULL);
  v2QDefaultInstance(nodeP);

  COR_CHECK_INT(nodeP->type, LdQAndNode);
  COR_CHECK_INT(nodeP->group.count, 3);

  LdQNode* orP     = nodeP->group.childV[1];
  LdQNode* linkedP = nodeP->group.childV[2];

  COR_CHECK(nodeP->group.childV[0]->term.defaultInstance == true);
  COR_CHECK(orP->group.childV[0]->term.defaultInstance == true);
  COR_CHECK(orP->group.childV[1]->term.defaultInstance == false);
  COR_CHECK_INT(linkedP->type, LdQLinkedNode);
  COR_CHECK(linkedP->linked.subQ->term.defaultInstance == true);
}
