package D363::Mod;
use strict; use warnings;
use Exporter;
our @ISA = qw(Exporter);
# D363: a computed @EXPORT built from other arrays (Autom4te::General's
# `our @EXPORT = (@export_vars, @export_subs, @export_forward_subs)` shape).
my @export_a = qw(foo bar);
my @export_b = qw(baz);
our @EXPORT = (@export_a, @export_b);
sub foo { return "foo" }
sub bar { return "bar" }
sub baz { return "baz" }
1;