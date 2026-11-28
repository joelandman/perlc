package TagMod;
use strict;
use warnings;

use Exporter ();
our @ISA = qw(Exporter);

our @EXPORT_OK = qw(red green blue scale);
our %EXPORT_TAGS = (
    colors => [qw(red green blue)],
    math => [qw(scale)],
);

sub red { return "red"; }
sub green { return "green"; }
sub blue { return "blue"; }
sub scale { my ($v) = @_; return $v * 2; }

1;
