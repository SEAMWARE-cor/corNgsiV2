//
// FILE            v2HeadersTest.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// v2TenantCreateSet: a tenant that is there, one that is made, one whose database cannot be set up
//
#include "corBase/corUnitTest.h"                         // COR_TEST, COR_CHECK*
#include "corNgsild/corNgsild.h"                         // corNgsild
#include "corRest/corRest.h"                             // corRest
#include "db/Tenant.h"                                   // Tenant

#include "v2Headers.h"                                   // v2TenantCreateSet, v2TenantSet

#include "broker.h"                                      // brokerRequest, brokerHeader, brokerTenants



static bool create(const char* service)
{
  brokerRequest(NULL);
  brokerHeader("Fiware-Service", service);

  return v2TenantCreateSet();
}


COR_TEST(aTenantIsMadeOnce)
{
  COR_CHECK(create("acme") == true);
  COR_CHECK_STR(corNgsild.tenantName, "acme");

  brokerTenants = false;                                  // it is there: not made again
  COR_CHECK(create("acme") == true);
  COR_CHECK_STR(corNgsild.tenantName, "acme");
}


COR_TEST(noTenantNamed)
{
  brokerTenants = false;
  COR_CHECK(create("") == true);
  COR_CHECK(corNgsild.tenantP == NULL);
}


COR_TEST(aTenantThatCannotBeSetUp)
{
  brokerTenants = false;
  COR_CHECK(create("acme") == false);
  COR_CHECK_INT(corRest.out.httpStatusCode, 500);
  COR_CHECK_STR(corRest.out.problemDetail, "the database of tenant 'acme' could not be set up (the broker's log says why)");
  COR_CHECK(corNgsild.tenantP == NULL);
}


COR_TEST(aNameThatIsNone)
{
  COR_CHECK(create("a b") == false);
  COR_CHECK_INT(corRest.out.httpStatusCode, 400);
  COR_CHECK_STR(corRest.out.problemDetail, "Fiware-Service: a space");
}
