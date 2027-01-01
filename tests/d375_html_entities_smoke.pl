# D375 smoke: HTML::Entities' decode_entities / _decode_entities /
# UNICODE_SUPPORT are NOT in HTML/Entities.pm — its line 159
# `require HTML::Parser; # for fast XS implemented decode_entities`
# means HTML::Parser's XS (Parser.so) provides them, and perlc does not
# run XS, so all three were "Undefined subroutine" (encode_entities,
# which IS in the .pm, worked). They are now implemented natively in
# perl_stdlib_method's HTML::Entities dispatch, matching real perl 3.86
# byte-for-byte. Real-world trigger: /usr/bin/cpan's
# HTML/HeadParser.pm:276 `BEGIN { *utf8_mode = sub { 1 } unless
# HTML::Entities::UNICODE_SUPPORT; }` (MVP #11).
use strict;
use HTML::Entities;

# the HeadParser BEGIN-block shape, verbatim
BEGIN {
    *utf8_mode = sub { 1 } unless HTML::Entities::UNICODE_SUPPORT;
}
print "US=", HTML::Entities::UNICODE_SUPPORT(), "\n";
# UNICODE_SUPPORT is true, so the `unless` skips the install and
# utf8_mode stays undefined (as in real perl) — the BEGIN block itself
# must not die on the call.
print "utf8_mode_installed=", (defined &utf8_mode ? "yes" : "no"), "\n";

# named + numeric decode (the module's 253-entry HTML 4.01 table)
print "named=[", decode_entities("&lt;&gt;&amp;&quot;&apos;"), "]\n";
print "num=[", decode_entities("&#65;&#x42;&#X43;&#230;"), "]\n";
print "mixed=[", decode_entities("V&aring;re b&oslash;r &#230res"), "]\n";

# the `decode` alias (HeadParser calls HTML::Entities::decode)
print "alias=[", HTML::Entities::decode("&lt;x&gt;"), "]\n";

# bare imported call
print "bare=[", decode_entities("&amp;bare"), "]\n";

# list vs scalar context (scalar decodes the FIRST arg only)
my @r = decode_entities("&lt;a&gt;", "&amp;b");
print "list_n=", scalar(@r), " list=[", join("|", @r), "]\n";
my $one = decode_entities("&lt;a&gt;", "&amp;b");
print "scalar_first=[$one]\n";

# _decode_entities: in-place, custom table, expand_prefix
my $s = "&lt; &foo";
my $t = { lt => "<", foo => "F", foobar => "B" };
my $ret = _decode_entities($s, $t);
print "de_ret=", (defined $ret ? "DEF" : "UNDEF"), " de_inplace=[$s]\n";
my $s2 = "&lt &foobar";
_decode_entities($s2, $t, 1);
print "expand=[$s2]\n";

# semicolon optional; unknown entities verbatim
print "semiopt=[", decode_entities("&lt &copy"), "]\n";
print "unknown=[", decode_entities("&foobar;&CenterDot;"), "]\n";

# encode_entities (inlined) unaffected
print "enc=[", encode_entities("<&>"), "]\n";