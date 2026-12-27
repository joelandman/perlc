# D344 deep: _options with hashrefs holding several keys (the flat pair
# list keeps key/value pairing regardless of iteration order), nested
# hashref values, the zero-arg call, and _options through a delegating
# sub (the Route::to call shape). Scalar context is not tested — see the
# smoke test's note (real perl returns the %{...} bucket count there).
use strict; use warnings;
use Mojo::Util;

# several keys: the destructured hash is identical whatever order the
# flat pair list comes out in
my ($s1, %d1) = Mojo::Util::_options({ a => 1, b => 2, c => 3 });
print "1 count=", scalar(keys %d1), " sum=", $d1{a} + $d1{b} + $d1{c}, "\n";

# nested hashref value survives as the same structure
my $inner = { deep => "value" };
my ($s2, %d2) = Mojo::Util::_options({ nested => $inner });
print "2 nested-reftype=[", ref($d2{nested}), "] deep=", $d2{nested}{deep}, "\n";

# zero args: @_ == 0 is not @_ == 1, and 0 % 2 == 0, so the even path
# with no hashref: (undef) — one undef element
my ($s3) = Mojo::Util::_options();
print "3 zero-name=", (defined $s3 ? $s3 : "undef"), "\n";

# through a delegating sub (Route::to's shape)
sub route_opts { return Mojo::Util::_options(@_) }
my ($s4, %d4) = route_opts({ cb => "inline", to => "action" });
print "4 delegated-to=[$d4{to}] cb=[$d4{cb}]\n";

# name + hashref where the hashref is EMPTY
my ($s5, %d5) = Mojo::Util::_options("opt", {});
print "5 empty-hash name=[$s5] count=", scalar(keys %d5), "\n";

# a hashref that is NOT the first arg, odd count -> shift, rest unchanged
my ($s6, %d6) = Mojo::Util::_options("x", { k => "v" }, "extra");
print "6 odd3 name=[$s6]\n";