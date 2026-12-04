# Without `use warnings` nothing is reported; a module that enables
# warnings in its own file does not turn them on here (D299d).
use lib 'tests/lib';
use D299Warn qw(joined);
my $x;
my $s = "a" . $x . joined(undef, "b");
my $n = $x + "abc";
print "$s $n\n";
