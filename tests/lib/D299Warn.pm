package D299Warn;
use strict;
use warnings;
our @EXPORT_OK = qw(joined);
use Exporter 'import';
sub joined { my ($a, $b) = @_; return "[" . $a . "|" . $b . "]" }
1;
