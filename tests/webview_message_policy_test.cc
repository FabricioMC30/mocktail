#include "webview/webview_helper_policy.h"

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace mocktail {
namespace webview {
namespace {

TEST(WebViewMessagePolicyTest, AcceptsExecuteRobloxJsonObjects) {
  const std::string input =
      R"({"moduleID":"Navigation","functionName":"navigateToFeature","params":{"params":{"feature":"CaptchaShown"}}})";
  std::string command;
  ASSERT_TRUE(ExtractExecuteRobloxCommand(input, &command));
  EXPECT_EQ(command, input);
  CaptchaEvent event;
  EXPECT_TRUE(ParseCaptchaEvent(command, &event));
  EXPECT_EQ(event.type, CaptchaEventType::kShown);
}

TEST(WebViewMessagePolicyTest, RejectsInvalidExecuteRobloxJson) {
  std::string command;
  for (std::string_view input : {"", "[]", "null", "{not-json}",
                                 R"({"command":42})"}) {
    EXPECT_FALSE(ExtractExecuteRobloxCommand(input, &command)) << input;
  }
}

TEST(WebViewMessagePolicyTest, ExtractsWkHybridCommandFromJsonEnvelope) {
  const std::string input =
      R"({"command":"{\"moduleID\":\"Navigation\",\"functionName\":\"navigateToFeature\",\"params\":{\"params\":{\"feature\":\"CaptchaSuccess\"}}}"})";
  std::string command;
  ASSERT_TRUE(ExtractRobloxWkHybridCommand(input, &command));
  CaptchaEvent event;
  EXPECT_TRUE(ParseCaptchaEvent(command, &event));
  EXPECT_EQ(event.type, CaptchaEventType::kSuccess);
}

TEST(WebViewMessagePolicyTest, RejectsInvalidWkHybridEnvelopes) {
  std::string command;
  for (std::string_view input : {"", "[]", R"({"command":42})",
                                 R"({"other":"value"})",
                                 R"({"command":""})"}) {
    EXPECT_FALSE(ExtractRobloxWkHybridCommand(input, &command)) << input;
  }
}

TEST(WebViewMessagePolicyTest, EnforcesMaximumEnvelopeAndCommandSize) {
  std::string command;
  const std::string oversized_object =
      R"({"payload":")" + std::string(kMaximumHybridCommandBytes, 'x') +
      R"("})";
  EXPECT_FALSE(ExtractExecuteRobloxCommand(oversized_object, &command));
  const std::string oversized_envelope =
      R"({"command":")" + std::string(kMaximumHybridCommandBytes + 1, 'x') +
      R"("})";
  EXPECT_FALSE(ExtractRobloxWkHybridCommand(oversized_envelope, &command));
}

}  // namespace
}  // namespace webview
}  // namespace mocktail
