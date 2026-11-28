package E::DefaultTag;
use strict;
use warnings;
use Exporter 'import';

# Regression fixture for the Exporter :DEFAULT tag handling: :DEFAULT is
# exactly @EXPORT (foo, bar). baz() lives in @EXPORT_OK and is therefore
# NOT imported by :DEFAULT or a bare `use`, and :other expands to its own
# full set. perlc must resolve the imported names to these user subs, not
# to any builtin.
our @EXPORT    = qw(foo bar);
our @EXPORT_OK = qw(baz);
our %EXPORT_TAGS = ( other => [qw(baz)] );

sub foo { return 1; }
sub bar { return 42; }
sub baz { return 7; }

1;
