# D299f: a program's own sub wins over a native module function of the
# same name that was not imported (List::Util, Test::More, Carp, ...).
use strict;
use warnings;
sub max { my $m = shift; for (@_) { $m = $_ if $_ > $m } "max=$m" }
sub sum { my $t = 0; $t += $_ for @_; "sum=$t" }
sub first { "first=$_[0]" }
sub ok { "ok(@_)" }
sub note { "note(@_)" }
sub croak { "croak(@_)" }
sub basename { "base(@_)" }
print max(3, 9, 4), " ", sum(1, 2, 3), " ", first("a", "b"), "\n";
print ok(1), " ", note("n"), " ", croak("c"), " ", basename("/x/y"), "\n";
my @l = (max(1, 2), first("z"));
print "@l\n";
