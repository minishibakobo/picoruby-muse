MRuby::Gem::Specification.new('picoruby-muse') do |spec|
  spec.license = 'MIT'
  spec.author  = 'bash0C7'
  spec.summary = 'Commands for Meta Muse in Ruby, on the firmware of the Muse Gadget SDK'

  spec.add_dependency 'mruby-task'
  spec.add_dependency 'picoruby-machine'

  spec.cc.include_paths << "#{dir}/include"
  spec.cc.include_paths << ENV.fetch('MUSE_CJSON_DIR')
end
