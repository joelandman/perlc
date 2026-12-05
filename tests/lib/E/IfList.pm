package E::IfList;
use strict;
use warnings;
use Exporter 'import';
# Fixture for `use if COND, MODULE => LIST` (MVP #4): only the names in
# the import list arrive.
our @EXPORT_OK = qw(alpha beta gamma);
sub alpha { return "A"; }
sub beta  { return "B"; }
sub gamma { return "G"; }
1;
