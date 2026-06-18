
#pragma once

#include <cpptrace/cpptrace.hpp>
#include <glaze/glaze.hpp>
#include <spdlog/fmt/bundled/core.h>
#include <spdlog/spdlog.h>
#include <utility>

template <typename T, typename BufferT>
[[maybe_unused]]
static T ReadJson(BufferT json_buffer) {
  T result{};
  // The server may send more fields than our structs declare. Ignore unknown
  // keys instead of aborting, so extra/new server fields don't crash parsing.
  auto json_error = glz::read<glz::opts{.error_on_unknown_keys = false}>(
      result, json_buffer); // parse json from string in json_buffer into result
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

// ryml::Tree ReadYaml(std::string file_name);