#!/bin/sh
set -eu
{
  printf 'begin; '
  cat "$1"
  printf '\nrescue Exception => e\n  puts "muse_ruby: the program ended: #{e.class}: #{e.message}"\nend\n'
} > "$2"
