# D344: Mojo::Util::_options — the option-list normalizer Routes::to uses
# (`my ($shortcut, %defaults) = Mojo::Util::_options(@_)`). Real body:
#
#   return ref $_[0] eq 'HASH' ? (undef, %{shift()}) : @_ if @_ == 1;
#   return shift, @_ if @_ % 2;
#   return ref $_[1] eq 'HASH' ? (shift, %{shift()}) : (undef, @_);
#
# perlc implements it natively (perl_util_options_list). All four shapes,
# destructured the way Routes::to destructures. Scalar context is NOT
# tested: real perl's scalar-context return is the %{...} hash-deref's
# scalar value (the bucket count), an implementation detail no Mojo code
# path depends on (Routes::to always destructures a list).
use strict; use warnings;
use Mojo::Util;

# shape 1: one hashref -> (undef, %hash)
my ($s1, %d1) = Mojo::Util::_options({ cb => "CODE", x => 1 });
print "1 name=", (defined $s1 ? $s1 : "undef"), " x=", $d1{x}, " cb=", $d1{cb}, "\n";

# shape 2: one non-hashref -> the list itself
my ($s2) = Mojo::Util::_options("home");
print "2 name=[$s2]\n";

# shape 3: odd count -> shift, @list unchanged
my ($s3, %d3) = Mojo::Util::_options("opt", 1, 2);
print "3 name=[$s3] d=", join(",", sort map { "$_=>$d3{$_}" } keys %d3), "\n";

# shape 4a: name + hashref -> (name, %hash)
my ($s4, %d4) = Mojo::Util::_options("opt", { cb => "X", y => 2 });
print "4 name=[$s4] y=", $d4{y}, " cb=", $d4{cb}, "\n";

# shape 4b: even count, no hashref -> (undef, @all)
my ($s5, %d5) = Mojo::Util::_options("a", "b");
print "5 name=", (defined $s5 ? $s5 : "undef"), " d=", join(",", sort map { "$_=>$d5{$_}" } keys %d5), "\n";

# the Route::to shape: a CODE ref survives the copy intact (ref preserved)
my $code = sub { return "action" };
my ($s7, %d7) = Mojo::Util::_options({ cb => $code });
print "7 cb-reftype=[", ref($d7{cb}), "] call=[", $d7{cb}->(), "]\n";