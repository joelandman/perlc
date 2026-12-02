# A closure that names a lexical only inside an eval string sees undef
# after the lexical's scope exits, even when another closure captures the
# same lexical by name (D298). The capturing closure keeps the value.
my ($strong, $weak);
{
    my $x = "value";
    $strong = sub { $x };
    $weak = sub { my $r = eval '$x'; defined $r ? $r : "undef" };
    print "inside the scope: ", $weak->(), "\n";
}
print "after: strong=", $strong->(), " weak=", $weak->(), "\n";
