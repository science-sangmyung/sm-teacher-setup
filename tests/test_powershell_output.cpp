#include "../native/powershell_output.h"
#include <cassert>
#include <iostream>

static int checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::cerr << "Failed line " << __LINE__ << ": " #x "\n"; return 1; } } while (0)

int main() {
  const std::string progress =
      "#< CLIXML\r\n<Objs Version=\"1.1.0.1\" xmlns=\"http://schemas.microsoft.com/powershell/2004/04\">"
      "<Obj S=\"progress\" RefId=\"0\"><MS><S N=\"AV\">Get-PrintJob</S></MS></Obj></Objs>\r\n";
  const std::string json =
      R"({"ok":true,"report":"[상명고 PC 자가진단 결과]\nPC: TEST {\"a\":1}","data":{"nicStatus":"ok","nicVal":"Wi-Fi"}})";
  const std::string status = "• 네트워크 연결: Wi-Fi, 이더넷\r\n• Windows 방화벽: 활성 (Domain, Private, Public)";

  CHECK(stripCliXml(status) == status);
  CHECK(stripCliXml(progress).empty());
  CHECK(stripCliXml(progress + status + "\r\n" + progress) == status);
  CHECK(stripCliXml(status + "\n#< CLIXML\n<Objs Version=\"1.1.0.1\"><Obj S=\"progress\">") == status);
  CHECK(stripCliXml("<Objs><Obj /></Objs>hello<Objs></Objs>") == "hello");
  CHECK(stripCliXml("<Objsidian>text</Objsidian>") == "<Objsidian>text</Objsidian>");

  CHECK(extractPsJson(json) == json);
  CHECK(extractPsJson("\xEF\xBB\xBF \r\n" + json + " \r\n") == json);
  CHECK(extractPsJson(progress + json + "\n" + progress) == json);
  CHECK(extractPsJson("stray line\n" + json + "\ntrailing") == json);
  CHECK(extractPsJson("#< CLIXML\n<Objs><I64 N=\"SourceId\">" + json + "17</I64></Objs>") == json);
  const std::string pretty = "{\n  \"ok\": true,\n  \"report\": \"정상\",\n  \"data\": [1, -2.5, true, null, {\"x\": \"\\uD55C\"}]\n}";
  CHECK(extractPsJson(pretty) == pretty);
  CHECK(extractPsJson("{\"note\":1}\n" + json) == json);
  CHECK(extractPsJson("").empty());
  CHECK(extractPsJson(progress).empty());
  CHECK(extractPsJson("{\"ok\":true,\"report\":\"broken\"").empty());
  CHECK(extractPsJson("{\"ok\":true,\"report\":\"x\",}").empty());
  CHECK(extractPsJson("{\"ok\":true,\"report\":\"x\",\"n\":01}").empty());
  CHECK(extractPsJson("{\"ok\":true,\"report\":\"x\",\"n\":}").empty());

  CHECK(selectPsOutput(false, 0, status, progress) == status);
  CHECK(selectPsOutput(false, 0, progress + status, "") == status);
  CHECK(selectPsOutput(false, 0, json, "warning") == json);
  const std::string literal = R"({"ok":true,"report":"#< CLIXML <Objs>literal</Objs>"})";
  CHECK(selectPsOutput(false, 0, literal, "") == literal);

  const std::string error =
      progress + "<Objs Version=\"1.1.0.1\"><S S=\"warning\">hidden</S>"
      "<S S=\"Error\">액세스가 거부되었습니다 &amp; 다시 시도_x000D__x000A_</S>"
      "<S S=\"Error\">At line:1 char:1_x000D__x000A_</S></Objs>";
  CHECK(selectPsOutput(false, 1, "partial output", error) == "액세스가 거부되었습니다 & 다시 시도");
  CHECK(selectPsOutput(false, 1, "ERR:랜선 연결을 확인해 주세요.", progress) == "ERR:랜선 연결을 확인해 주세요.");
  CHECK(selectPsOutput(false, 1, "", progress).empty());
  CHECK(selectPsOutput(false, 1, "", "plain error\r\n") == "plain error");
  CHECK(selectPsOutput(true, 124, json, error) == "작업 시간이 초과되었습니다. 다시 시도해 주세요.");
  CHECK(limitPsText(std::string(1000, 'a')).size() < 910);
  std::string korean;
  for (int i = 0; i < 400; ++i) korean += "가";
  CHECK(limitPsText(korean).substr(0, 900).size() == 900);
  CHECK(limitPsText(korean, 901).size() == 900 + std::string("…").size());

  std::cout << "PASS: " << checks << " native output checks\n";
  return 0;
}
