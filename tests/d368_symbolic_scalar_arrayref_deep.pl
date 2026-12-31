# D368 deep: symbolic scalar/array references — the refs ALIAS the global
# cells (Safe.pm's share_from relies on this), package resolution, the
# Safe.pm-style package-qualified concat name, and the named-ref + D367
# hash-ref regressions.
no strict 'refs';
our $foo = 42;
our @bar = (1, 2, 3);
our %hsh = (k => 1);

# \${EXPR} — symbolic scalar ref, and it aliases $main::foo
my $sr = \${"foo"};
print "scalar-ref=[", ref($sr), " ", $$sr, "]\n";
$$sr = 99;
print "scalar-alias=[", $foo, "]\n";

# \@{EXPR} and \@scalar — symbolic array refs, aliasing @main::bar
my $ar = \@{"bar"};
print "array-brace=[", ref($ar), " ", scalar(@$ar), "]\n";
my $n = "bar";
my $ar2 = \@{$n};
push @$ar2, 4;
print "array-alias=[", scalar(@bar), "]\n";

# \%{EXPR} (D367) still works
my $hr = \%{"hsh"};
print "hash=[", ref($hr), " ", join(",", sort keys %$hr), "]\n";

# named refs — regression
our @named = (7, 8);
my $nr = \@named;
print "named-array=[", ref($nr), " ", scalar(@$nr), "]\n";
our $ns = 3;
my $nsr = \$ns;
print "named-scalar=[", ref($nsr), " ", $$nsr, "]\n";

# Safe.pm-style: a package-qualified concat name resolves absolutely
package P;
our $x = 5;
our @y = (9);
package main;
my $pkg = "P";
my $var = "x";
my $psr = \${$pkg . "::" . $var};     # ref to $P::x
my $par = \@{$pkg . "::" . "y"};      # ref to @P::y
print "safe-style=[", $$psr, " ", scalar(@$par), "]\n";