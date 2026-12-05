# D299h: Getopt::Long::Parser (new, configure, getoptions) and option
# callbacks; indirect-object `new Class`.
use strict;
use warnings;
use Getopt::Long;
our %C;
@ARGV = qw(-v -dd --name=fmt rest);
my $p = new Getopt::Long::Parser;
print ref($p), "\n";
$p->configure("bundling");
my $ok = $p->getoptions("v" => \$C{v}, "d+" => \$C{d}, "name=s" => sub { $C{name} = "$_[0]:$_[1]" });
print "ok=$ok v=$C{v} d=$C{d} name=$C{name} ARGV=@ARGV\n";
