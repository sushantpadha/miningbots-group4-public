#pragma once

#include <cpptrace/cpptrace.hpp>
#include <glaze/glaze.hpp>
#include <nlohmann/json.hpp>
#include <spdlog/fmt/bundled/core.h>
#include <spdlog/spdlog.h>
#include "json/error_response.h"
#include <utility>
#include <sys/select.h>
#include <unistd.h>
#include <csignal>
#include <iostream>

template <typename T, typename BufferT>
[[maybe_unused]]
static T ReadJson(BufferT json_buffer) {
  T result{};
  auto json_error = glz::read_json(result, json_buffer); // parse json from string in json_buffer into result
  if (json_error) { // IF an error occurs while parsing,
    auto error_message =
        fmt::format("{}", glz::format_error(json_error, json_buffer));
    SPDLOG_ERROR(error_message);
    cpptrace::generate_trace().print();

    throw std::runtime_error(error_message); // rasie an error message
  }
  return result;
}

template <typename T, typename ParseError>
[[maybe_unused]]
static std::pair<T, ParseError>
ReadJsonWithError(std::string_view json_buffer) {
  T result{};
  ParseError parse_error = glz::read_json(result, json_buffer);

  return std::make_pair(result, parse_error);
}

[[maybe_unused]]
static std::string ReadFile(std::string file_name) {
  std::ifstream infile(file_name);
  if (infile.fail()) {
    auto error_message = fmt::format("Error reading file: \"{}\" ", file_name);
    SPDLOG_ERROR(error_message);
    throw std::runtime_error(error_message);
  }
  std::ostringstream str_stream;
  str_stream << infile.rdbuf();
  return str_stream.str();
}

[[maybe_unused]]
static std::string PrettyPrintJson(std::string_view json_str) {
  nlohmann::json j = nlohmann::json::parse(json_str);
  return j.dump(4);
}

[[maybe_unused]]
static void ThrowExceptionIfError(std::string_view response_text) {
  if (response_text.starts_with("{\"err")) {
    auto error_response =
        ReadJson<miningbots::json::ErrorResponse>(response_text);
    throw std::runtime_error(std::string{response_text});
  }
}

[[maybe_unused]]
static std::string ReadLineWithSelectOrFlag(volatile sig_atomic_t* flag_ptr) {
  std::string result;
  char c = 0;
  while (*flag_ptr) {
    fd_set readfds;
    FD_ZERO(&readfds);
    FD_SET(STDIN_FILENO, &readfds);
    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 200000; // 200ms
    int ret = select(STDIN_FILENO + 1, &readfds, nullptr, nullptr, &tv);
    if (ret > 0 && FD_ISSET(STDIN_FILENO, &readfds)) {
      ssize_t n = read(STDIN_FILENO, &c, 1);
      if (n <= 0) {
        std::cin.setstate(std::ios::eofbit);
        break;
      }
      if (c == '\n') break;
      result += c;
    } else if (ret < 0) {
      break;
    }
    // If ret == 0, just loop again and check flag
  }
  return result;
}

[[maybe_unused]]
static std::string GetTillSpace(std::string input){
  std::istringstream iss(input);
  std::string word;
  iss >> word; // word now contains the substring up to the first space
  return word;
}

// ryml::Tree ReadYaml(std::string file_name);