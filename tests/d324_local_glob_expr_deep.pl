# D324 deep: computed-typeglob local — several namespace shapes, a
# localized CODE ref called qualified and through a symbolic deref, and a
# sub that takes arguments. In-scope only (see smoke): perlc assigns
# without a scope-exit restore (the D160 precedent), real perl restores.
use strict; use warnings;
no strict 'refs';

# a fresh package name
{
    local *{"D324Deep::alpha"} = sub { return "alpha" };
    print "1 alpha=[", D324Deep::alpha(), "]\n";
}

# interpolation in the name
my $ns = "D324Deep";
{
    local *{"${ns}::beta"} = sub { return "beta" };
    print "2 beta=[", D324Deep::beta(), "]\n";
}

# a sub that takes arguments
{
    local *{"D324Deep::gamma"} = sub { my @a = @_; return "gamma(" . join(",", @a) . ")" };
    print "3 gamma=[", D324Deep::gamma(1, 2, 3), "]\n";
}

# the localized sub is callable repeatedly
{
    local *{"D324Deep::eps"} = sub { return "eps" };
    print "4 eps=[", D324Deep::eps(), D324Deep::eps(), "]\n";
}