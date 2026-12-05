package E::IfDebug;
use strict;
use warnings;
use Exporter 'import';
# Fixture for `use if` inside a module (MVP #4): the condition is the
# module's own constant and the host's platform.
use constant TRACE => 0;
use if TRACE, 'E::IfFlag';
use if $^O ne 'MSWin32', 'E::IfList' => qw(gamma);
our @EXPORT = qw(debug_state);
sub debug_state {
    return join ",", (defined &enabled ? "flag" : "noflag"),
                     (defined &gamma ? gamma() : "nogamma");
}
1;
