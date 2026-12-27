#pragma once
#include <cctype>
#include <cstdio>
#include <string>
#include <vector>

static std::string trimPs(const std::string& s) {
  size_t a = 0, b = s.size();
  if (s.compare(0, 3, "\xEF\xBB\xBF") == 0) a = 3;
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

static bool psStarts(const std::string& s, size_t i, const char* p) {
  return s.compare(i, std::char_traits<char>::length(p), p) == 0;
}

static bool psCliBlock(const std::string& s, size_t i) {
  if (!psStarts(s, i, "<Objs")) return false;
  size_t n = i + 5;
  return n == s.size() || s[n] == '>' || s[n] == '/' ||
         std::isspace(static_cast<unsigned char>(s[n]));
}

static std::string stripCliXml(const std::string& s) {
  std::string out;
  bool removed = false;
  for (size_t i = 0; i < s.size();) {
    if (psStarts(s, i, "#< CLIXML")) {
      i += 9;
      removed = true;
    } else if (psCliBlock(s, i)) {
      size_t end = s.find("</Objs>", i);
      removed = true;
      if (end == std::string::npos) break;
      i = end + 7;
    } else {
      out.push_back(s[i++]);
    }
  }
  if (!removed) return trimPs(s);
  std::string lines;
  size_t pos = 0;
  while (pos <= out.size()) {
    size_t end = out.find('\n', pos);
    std::string line = trimPs(out.substr(pos, end == std::string::npos ? std::string::npos : end - pos));
    if (!line.empty()) {
      if (!lines.empty()) lines += "\r\n";
      lines += line;
    }
    if (end == std::string::npos) break;
    pos = end + 1;
  }
  return lines;
}

static int psHex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static void psAppendUtf8(std::string& out, unsigned int cp) {
  if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return;
  if (cp < 0x80) out.push_back(static_cast<char>(cp));
  else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 63)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 63)));
    out.push_back(static_cast<char>(0x80 | (cp & 63)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 63)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 63)));
    out.push_back(static_cast<char>(0x80 | (cp & 63)));
  }
}

static std::string psDecodeError(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size();) {
    if (s[i] == '_' && i + 6 < s.size() && s[i + 1] == 'x' && s[i + 6] == '_') {
      unsigned int cp = 0;
      bool ok = true;
      for (size_t k = 2; k < 6; ++k) {
        int h = psHex(s[i + k]);
        if (h < 0) { ok = false; break; }
        cp = cp * 16 + static_cast<unsigned int>(h);
      }
      if (ok) { psAppendUtf8(out, cp); i += 7; continue; }
    }
    if (s[i] == '&') {
      const char* entities[] = {"&lt;", "&gt;", "&amp;", "&quot;", "&apos;"};
      const char chars[] = {'<', '>', '&', '"', '\''};
      bool found = false;
      for (size_t k = 0; k < 5; ++k) {
        if (psStarts(s, i, entities[k])) {
          out.push_back(chars[k]);
          i += std::char_traits<char>::length(entities[k]);
          found = true;
          break;
        }
      }
      if (found) continue;
    }
    out.push_back(s[i++]);
  }
  return out;
}

static std::string limitPsText(std::string s, size_t maxBytes = 900) {
  s = trimPs(s);
  if (s.size() <= maxBytes) return s;
  size_t n = maxBytes;
  while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
  return trimPs(s.substr(0, n)) + "…";
}

// Keep actual PowerShell error records, but never show serialized progress data.
static std::string cleanPsError(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size();) {
    if (psStarts(s, i, "#< CLIXML")) {
      i += 9;
    } else if (psCliBlock(s, i)) {
      size_t end = s.find("</Objs>", i);
      size_t stop = end == std::string::npos ? s.size() : end;
      size_t p = i;
      while ((p = s.find("<S ", p)) != std::string::npos && p < stop) {
        size_t tagEnd = s.find('>', p);
        if (tagEnd == std::string::npos || tagEnd >= stop) break;
        size_t close = s.find("</S>", tagEnd + 1);
        if (close == std::string::npos || close > stop) break;
        std::string tag = s.substr(p, tagEnd - p + 1);
        if (tag.find("S=\"Error\"") != std::string::npos) {
          out += psDecodeError(s.substr(tagEnd + 1, close - tagEnd - 1));
        }
        p = close + 4;
      }
      i = end == std::string::npos ? s.size() : end + 7;
    } else {
      out.push_back(s[i++]);
    }
  }
  out = trimPs(out);
  // PowerShell appends source location and category details after the message.
  size_t pos = 0;
  while (pos < out.size()) {
    size_t end = out.find('\n', pos);
    std::string line = trimPs(out.substr(pos, end == std::string::npos ? std::string::npos : end - pos));
    if (pos > 0 && (line.rfind("At line:", 0) == 0 || line.rfind("+ CategoryInfo", 0) == 0 ||
                    line.rfind("+ FullyQualifiedErrorId", 0) == 0 ||
                    (line.find("줄:") != std::string::npos && line.find("문자:") != std::string::npos))) {
      out = trimPs(out.substr(0, pos));
      break;
    }
    if (end == std::string::npos) break;
    pos = end + 1;
  }
  return limitPsText(out);
}

class PsJsonParser {
 public:
  explicit PsJsonParser(const std::string& s) : s_(s) {}
  bool objectAt(size_t start, size_t& end, bool& hasOk, bool& hasReport) {
    p_ = start;
    hasOk = hasReport = false;
    if (p_ >= s_.size() || s_[p_] != '{') return false;
    ++p_;
    ws();
    if (take('}')) { end = p_; return true; }
    while (p_ < s_.size()) {
      ws();
      size_t keyStart = p_;
      if (!str()) return false;
      std::string key = s_.substr(keyStart, p_ - keyStart);
      ws();
      if (!take(':')) return false;
      if (!value(1)) return false;
      if (key == "\"ok\"") hasOk = true;
      if (key == "\"report\"") hasReport = true;
      ws();
      if (take('}')) { end = p_; return true; }
      if (!take(',')) return false;
    }
    return false;
  }

 private:
  const std::string& s_;
  size_t p_ = 0;
  void ws() {
    while (p_ < s_.size() && (s_[p_] == ' ' || s_[p_] == '\t' || s_[p_] == '\r' || s_[p_] == '\n')) ++p_;
  }
  bool take(char c) {
    if (p_ < s_.size() && s_[p_] == c) { ++p_; return true; }
    return false;
  }
  bool digit() const { return p_ < s_.size() && s_[p_] >= '0' && s_[p_] <= '9'; }
  bool str() {
    if (!take('"')) return false;
    while (p_ < s_.size()) {
      unsigned char c = static_cast<unsigned char>(s_[p_++]);
      if (c == '"') return true;
      if (c < 0x20) return false;
      if (c == '\\') {
        if (p_ >= s_.size()) return false;
        char e = s_[p_++];
        if (e == 'u') {
          for (int k = 0; k < 4; ++k) {
            if (p_ >= s_.size() || psHex(s_[p_++]) < 0) return false;
          }
        } else if (e != '"' && e != '\\' && e != '/' && e != 'b' && e != 'f' && e != 'n' && e != 'r' && e != 't') {
          return false;
        }
      }
    }
    return false;
  }
  bool number() {
    take('-');
    if (take('0')) {
    } else {
      if (!digit()) return false;
      while (digit()) ++p_;
    }
    if (take('.')) {
      if (!digit()) return false;
      while (digit()) ++p_;
    }
    if (take('e') || take('E')) {
      if (!take('+')) take('-');
      if (!digit()) return false;
      while (digit()) ++p_;
    }
    return true;
  }
  bool literal(const char* l) {
    if (!psStarts(s_, p_, l)) return false;
    p_ += std::char_traits<char>::length(l);
    return true;
  }
  bool value(int depth) {
    if (depth > 64) return false;
    ws();
    if (p_ >= s_.size()) return false;
    char c = s_[p_];
    if (c == '"') return str();
    if (c == '{') {
      ++p_; ws();
      if (take('}')) return true;
      do {
        ws();
        if (!str()) return false;
        ws();
        if (!take(':') || !value(depth + 1)) return false;
        ws();
        if (take('}')) return true;
      } while (take(','));
      return false;
    }
    if (c == '[') {
      ++p_; ws();
      if (take(']')) return true;
      do {
        if (!value(depth + 1)) return false;
        ws();
        if (take(']')) return true;
      } while (take(','));
      return false;
    }
    if (c == 't') return literal("true");
    if (c == 'f') return literal("false");
    if (c == 'n') return literal("null");
    return number();
  }
};

static bool isPsJsonObject(const std::string& s) {
  if (s.empty()) return false;
  PsJsonParser p(s);
  size_t end = 0;
  bool ok = false, report = false;
  return p.objectAt(0, end, ok, report) && end == s.size();
}

static std::string extractPsJson(const std::string& input) {
  std::string s = trimPs(input);
  PsJsonParser parser(s);
  std::string generic;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '{') continue;
    size_t end = 0;
    bool ok = false, report = false;
    if (parser.objectAt(i, end, ok, report)) {
      std::string candidate = s.substr(i, end - i);
      if (ok && report) return candidate;
      if (generic.empty() && ok) generic = candidate;
      i = end - 1;
    }
  }
  return generic;
}

static std::string selectPsOutput(bool timedOut, unsigned long exitCode,
                                  const std::string& stdoutText, const std::string& stderrText) {
  if (timedOut) return "작업 시간이 초과되었습니다. 다시 시도해 주세요.";
  std::string out = trimPs(stdoutText);
  if (exitCode == 0) {
    if (isPsJsonObject(out)) return out;
    return stripCliXml(out);
  }
  std::string cleanOut = stripCliXml(out);
  size_t pos = 0;
  while (pos < cleanOut.size()) {
    size_t end = cleanOut.find('\n', pos);
    std::string line = trimPs(cleanOut.substr(pos, end == std::string::npos ? std::string::npos : end - pos));
    if (line.rfind("ERR:", 0) == 0) return limitPsText(line);
    if (end == std::string::npos) break;
    pos = end + 1;
  }
  std::string err = cleanPsError(stderrText);
  if (!err.empty()) return err;
  // Preserve a plain-text message emitted intentionally by older scripts.
  if (!cleanOut.empty() && cleanOut.front() != '{') return limitPsText(cleanOut);
  return "";
}
