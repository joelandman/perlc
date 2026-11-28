package ComposeMod;
use strict;
use warnings;

use Exporter ();
our @ISA = qw(Exporter);
our @EXPORT_OK = qw(process);

use Helper qw(doubler halver);

sub process {
    my ($v) = @_;
    return doubler(halver($v));
}

1;
