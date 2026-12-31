# D368 smoke: symbolic SCALAR and ARRAY references — \${EXPR} and
# \@{EXPR} / \@scalar. Before this, \${EXPR} and \@{EXPR} were hard parse
# errors and \@scalar silently yielded an empty ref. Safe.pm's share_from
# uses all of these (\${...}, \@{...}, \%{...}).
no strict 'refs';
our $foo = 42;
our @bar = (1, 2, 3);
my $sr = \${"foo"};
my $ar = \@{"bar"};
print "scalar=[", ref($sr), " ", $$sr, "]\n";
print "array=[",  ref($ar), " ", scalar(@$ar), "]\n";