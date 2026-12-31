# Copyright (c) 2026-present The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
#
# Asks App Store Connect for the app with an API key, to show whether the key
# works before a package is sent with it:
#
#   ruby ios/check_store_key.rb <key file> <key id> <issuer id> <bundle id>
#
# Prints the answer's status, the app's id, and which kind of key it is. The
# last line is "mode=team", "mode=individual" or "mode=none". It never prints
# the key or the token made from it.
require 'base64'
require 'json'
require 'net/http'
require 'openssl'

path, kid, issuer, bundle = ARGV
abort 'usage: check_store_key.rb <key file> <key id> <issuer id> <bundle id>' unless bundle

pem = File.binread(path)
puts "key file: #{pem.bytesize} bytes, first line \"#{pem.lines.first.to_s.strip[0, 40]}\""
puts "key id: #{kid.length} characters; issuer id: #{issuer.length} characters, " \
     "#{issuer.match?(/\A\h{8}-\h{4}-\h{4}-\h{4}-\h{12}\z/) ? 'shaped like an issuer id' : 'NOT shaped like an issuer id'}"
# Short fingerprints, to compare with the ids shown in App Store Connect
# without printing them: the first 8 hex digits of each one's SHA-256.
puts "key id fingerprint #{OpenSSL::Digest::SHA256.hexdigest(kid)[0, 8]}, " \
     "issuer id fingerprint #{OpenSSL::Digest::SHA256.hexdigest(issuer)[0, 8]}"
begin
  key = OpenSSL::PKey.read(pem)
rescue OpenSSL::PKey::PKeyError => e
  puts "the key file cannot be read as a private key (#{e.class})"
  puts 'mode=none'
  exit 0
end

def token(key, kid, claims)
  enc = ->(s) { Base64.urlsafe_encode64(s, padding: false) }
  now = Time.now.to_i
  head = enc.call(JSON.generate({ alg: 'ES256', kid: kid, typ: 'JWT' }))
  body = enc.call(JSON.generate(claims.merge(iat: now, exp: now + 600, aud: 'appstoreconnect-v1')))
  der = key.sign(OpenSSL::Digest.new('SHA256'), "#{head}.#{body}")
  r, s = OpenSSL::ASN1.decode(der).value.map { |v| v.value.to_s(2).rjust(32, "\x00".b) }
  "#{head}.#{body}.#{enc.call(r + s)}"
end

def ask(tok, bundle)
  uri = URI("https://api.appstoreconnect.apple.com/v1/apps?filter%5BbundleId%5D=#{bundle}")
  Net::HTTP.start(uri.host, 443, use_ssl: true, open_timeout: 20, read_timeout: 30) do |http|
    http.get(uri.request_uri, { 'Authorization' => "Bearer #{tok}" })
  end
end

mode = 'none'
{ 'team' => { iss: issuer }, 'individual' => { sub: 'user' } }.each do |name, claims|
  res = ask(token(key, kid, claims), bundle)
  puts "as a #{name} key: HTTP #{res.code}"
  data = begin
    JSON.parse(res.body)
  rescue JSON::ParserError
    {}
  end
  if res.code == '200'
    apps = (data['data'] || []).map { |a| "#{a['id']} (#{a.dig('attributes', 'name')})" }
    puts apps.empty? ? '  the key works, but it sees no app with that bundle id' : "  app: #{apps.join(', ')}"
    mode = name
    break
  end
  (data['errors'] || []).each { |e| puts "  #{e['code']}: #{e['title']} #{e['detail']}" }
end
puts "mode=#{mode}"
