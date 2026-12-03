# A die that leaves the scope of a lexical a closure names only inside an
# eval string still detaches it: the eval closure sees undef afterwards,
# a closure that captures the name keeps the value (D299).
no warnings 'closure';
my ($weak, $strong, $only);
eval {
    my $x = "value";
    $weak = sub { my $r = eval '$x'; defined $r ? $r : "undef" };
    $strong = sub { $x };
    die "boom\n";
};
print "caught: $@";
print "weak=", $weak->(), " strong=", $strong->(), "\n";
eval {
    my $y = "alone";
    $only = sub { my $r = eval '$y'; defined $r ? $r : "undef" };
    die "again\n";
};
print "caught: $@";
print "only=", $only->(), "\n";
