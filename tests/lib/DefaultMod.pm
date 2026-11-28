package DefaultMod;
use strict;
use warnings;

use Exporter ();
our @ISA = qw(Exporter);

our @EXPORT = qw(add sub2);
my $X = 100;

sub add {
    my ($a, $b) = @_;
    return $a + $b;
}

sub sub2 {
    return $X;
}

1;
