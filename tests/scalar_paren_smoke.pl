# `scalar(EXPR)` in a list-context position yields one scalar (D299):
# `return scalar(keys %h)` returned the key list.
my %h = (a => 1, b => 2, c => 3);
sub nkeys { return scalar(keys %h) }
sub nvals { scalar(values %h) }
my @r = (nkeys(), nvals(), scalar(grep { $_ > 1 } values %h));
print "@r\n";
