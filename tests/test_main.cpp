#include "TestHarness.h"
#include "TinySIP.h"

int main() {
  // the tests check results, not the log; the logger tests switch it on themselves
  SipLogger::logger.setLevel(SipLogLevel::Off);
  int failedTests = 0;
  for (auto& t : testCases()) {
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
  printf("%d test(s), %d failed\n", (int)testCases().size(), failedTests);
  return failedTests ? 1 : 0;
}
