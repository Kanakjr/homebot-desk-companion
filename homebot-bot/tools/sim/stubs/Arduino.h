// Minimal Arduino shim so src/ui.cpp builds on the desktop for previews.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>
#include <algorithm>

class String {
 public:
  String(const char *s = "") : s_(s ? s : "") {}
  String(const std::string &s) : s_(s) {}
  String(int v) : s_(std::to_string(v)) {}
  const char *c_str() const { return s_.c_str(); }
  int indexOf(const char *t) const {
    auto p = s_.find(t);
    return p == std::string::npos ? -1 : (int)p;
  }
  void toLowerCase() { std::transform(s_.begin(), s_.end(), s_.begin(), ::tolower); }
  void trim() {
    size_t a = s_.find_first_not_of(" \t\r\n"), b = s_.find_last_not_of(" \t\r\n");
    s_ = a == std::string::npos ? "" : s_.substr(a, b - a + 1);
  }
  String operator+(const String &o) const { return String(s_ + o.s_); }
  String operator+(const char *o) const { return String(s_ + o); }

 private:
  std::string s_;
};
inline String operator+(const char *a, const String &b) { return String(a) + b; }
