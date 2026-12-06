#include <stdlib.h>
#include <string.h>

#include "TestHarness.h"
#include "TinySIP.h"

int main() {
  // the tests check results, not the log; the logger tests switch it on themselves
  SipLogger::logger.setLevel(SipLogLevel::Off);
  if (getenv("TEST_LOG")) SipLogger::logger.setLevel(SipLogLevel::Debug);  // TEST_LOG=1: the SIP log
  int failedTests = 0;
  // TEST_FILTER=text runs only the tests whose name contains text
  const char* filter = getenv("TEST_FILTER");
  int run = 0;
  for (auto& t : testCases()) {
    if (filter && !strstr(t.name, filter)) continue;
    run++;
    int before = testFailures();
    printf("[ RUN  ] %s\n", t.name);
    t.fn();
    if (testFailures() != before) {
      failedTests++;
      printf("[ FAIL ] %s\n", t.name);
    } else {
      printf("[  OK  ] %s\n", t.name);
    }
  }
  printf("%d test(s), %d failed\n", run, failedTests);
  return failedTests ? 1 : 0;
}
