package MyMod;
use strict;
use warnings;

use Exporter ();
our @ISA = qw(Exporter);

our @EXPORT_OK = qw(add greet counter);
my $COUNTER = 0;

sub add {
    my ($a, $b) = @_;
    return $a + $b;
}

sub greet {
    my ($name) = @_;
    return "Hello, $name!";
}

sub counter {
    $COUNTER++;
    return $COUNTER;
}

1;
