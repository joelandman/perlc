# D299h: Getopt::Long, deeper: callbacks for flags, negatable, values,
# lists and hashes (name, key, value), a Parser with config => [...],
# the global configuration restored after the parser runs, and
# indirect-object calls with arguments.
use strict;
use warnings;
use Getopt::Long;
our (%seen, @log);
@ARGV = qw(-w --no-color -s /tmp --tag a --tag b --def k=v --def x=y --debug --debug file1 file2);
my $d = {
    "with-colons|w!" => sub { push @log, "w=$_[1]" },
    "color!"         => sub { push @log, "color=$_[1]" },
    "state-dir|s=s"  => sub { push @log, "dir=$_[1]" },
    "tag=s"          => sub { push @log, "tag=$_[1]" },
    "def=s%"         => sub { push @log, "def=$_[1]/$_[2]" },
    "debug|d"        => sub { $seen{debug} += $_[1] },
};
my $p = Getopt::Long::Parser->new(config => ["no_ignore_case"]);
my $ok = $p->getoptions(%$d);
print "1: ok=$ok @log debug=$seen{debug} ARGV=@ARGV\n";
@ARGV = qw(-ab);
my %o;
GetOptions("ab" => \$o{ab}, "a" => \$o{a}, "b" => \$o{b});
print "2: ab=", ($o{ab} // "u"), " a=", ($o{a} // "u"), " b=", ($o{b} // "u"), "\n";
my $q = new Getopt::Long::Parser(config => ["bundling"]);
@ARGV = qw(-ab);
%o = ();
$q->getoptions("a" => \$o{a}, "b" => \$o{b});
print "3: a=", ($o{a} // "u"), " b=", ($o{b} // "u"), " ARGV=@ARGV\n";
@ARGV = qw(--help);
GetOptions("help|h" => sub { print "4: help called as $_[0]\n" });
package Counter;
sub new { my ($c, %a) = @_; bless { n => $a{start} // 0 }, $c }
package main;
my $c1 = new Counter(start => 5);
my $c2 = new Counter;
print "5: ", ref($c1), " $c1->{n} $c2->{n}\n";
