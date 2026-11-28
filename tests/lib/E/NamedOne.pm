package E::NamedOne;
use strict;
use warnings;
use Exporter 'import';

# Regression fixture for Exporter import by explicit name: a single
# exported one() that must resolve to THIS user sub (returns 42), both
# when bare-imported and when listed in a qw() list, and via its fully
# qualified name.
our @EXPORT = qw(one);

sub one { return 42; }

1;
