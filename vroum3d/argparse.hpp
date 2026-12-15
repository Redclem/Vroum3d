#ifndef VROUM3D_ARGPARSE_HPP_INCLUDED
#define VROUM3D_ARGPARSE_HPP_INCLUDED

#include <format>
#include <stdexcept>
#include <string_view>

namespace Vroum3d::Argparse
{
using arg_t = std::string_view;

struct Flag
{
  Flag(const arg_t sw) : name(sw) {}

  void parse_with_value(arg_t) { throw std::runtime_error(std::format("Argument flag {} does not take a value.", name)); }

  bool parse_following_value(arg_t _) { return false; }

  void parse_no_arg() { set = true; }

public:
  arg_t name;
  std::string_view description;
  bool set = false;
};


} // namespace Vroum3d::Argparse

#endif
