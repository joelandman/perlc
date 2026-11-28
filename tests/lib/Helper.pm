package Helper;
use strict;
use warnings;

use Exporter ();
our @ISA = qw(Exporter);
our @EXPORT_OK = qw(doubler halver);

sub doubler { my ($v) = @_; return $v * 2; }
sub halver  { my ($v) = @_; return $v / 2; }

1;
