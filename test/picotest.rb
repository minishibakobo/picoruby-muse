# Runs the *_test.rb files of this directory on PicoRuby, with test/mock in place of the board.
# ruby test/picotest.rb PICORUBY_SOURCE PICORUBY_COMMAND
require "json"
require "tmpdir"

source, ENV["RUBY"] = ARGV
require "#{source}/mrbgems/picoruby-picotest/mrblib/picotest"

root = File.expand_path("..", __dir__)
Dir.mktmpdir do |directory|
  runner = Picotest::Runner.new(__dir__, tmpdir: directory, load_files: Dir["#{root}/mrblib/*.rb", "#{__dir__}/mock/*.rb"].sort)
  exit 1 unless runner.run.zero?
end
