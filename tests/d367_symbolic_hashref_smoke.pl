# D367 smoke: symbolic hash references — \%$name and \%{EXPR}. Before this,
# `\%$n` mis-lexed the `$` as the hash name (a parse error in call-argument
# position — B.pm's `\%$fullname` — and a silently-empty ref in assignment),
# and `\%{EXPR}` was a hard parse error.
no strict 'refs';
%main::Foo = (a=>1, b=>2);
our %named = (n=>1);
sub show { my $r = $_[0]; return join(",", sort keys %$r); }
print "named=[",   show(\%named), "]\n";        # named \%h regression
my $q = "main::Foo";
print "symbolic=[", show(\%$q), "]\n";          # \%$name
print "brace=[",    show(\%{"main::Foo"}), "]\n"; # \%{EXPR}