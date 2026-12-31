# Copyright (c) 2026-present The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
#
# Sets manual signing on the Runner target for a store build:
#
#   ruby ios/set_release_signing.rb <team id> <provisioning profile name>
#
# Used by the "Mobile wallet" workflow on its build machine. The project in
# the repository stays without a team, so nothing about the signing identity
# is committed.
require 'xcodeproj'

team, profile = ARGV
abort 'usage: set_release_signing.rb <team id> <provisioning profile name>' unless team && profile

path = File.join(__dir__, 'Runner.xcodeproj')
project = Xcodeproj::Project.open(path)
runner = project.targets.find { |t| t.name == 'Runner' } or abort 'no Runner target'
runner.build_configurations.each do |config|
  next unless %w[Release Profile].include?(config.name)
  s = config.build_settings
  s['DEVELOPMENT_TEAM'] = team
  s['CODE_SIGN_STYLE'] = 'Manual'
  s['CODE_SIGN_IDENTITY'] = 'Apple Distribution'
  s['CODE_SIGN_IDENTITY[sdk=iphoneos*]'] = 'Apple Distribution'
  s['PROVISIONING_PROFILE_SPECIFIER'] = profile
end
project.save
puts "Runner is set to sign for team #{team} with profile \"#{profile}\"."
