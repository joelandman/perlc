package D363::Mod2;
use strict; use warnings;
use Exporter;
our @ISA = qw(Exporter);
# D363 deep: computed @EXPORT from several arrays, with the &-sigil export
# style Autom4te::General actually uses (`qw(&debug &getopt &shell_quote ...)`).
my @subs  = qw(&one &two);
my @more  = qw(&three);
our @EXPORT = (@subs, @more);
sub one   { return 1 }
sub two   { return 2 }
sub three { return 3 }
1;