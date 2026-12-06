# D309 deep: spec lists from qw, arrays and mixed literals; ignore_case
# collisions warn "Duplicate specification" (json_pp's v / V) and the
# later spec wins; `:s` / `:i` with and without a value; negation.
use strict; use warnings;
use Getopt::Long;
$SIG{__WARN__} = sub { print "warn: $_[0]" };
sub run {
    my ($argv, @spec) = @_;
    @ARGV = @$argv;
    my %o;
    my $ok = GetOptions(\%o, @spec);
    print "ok=", ($ok ? 1 : 0), " ", join(",", map { "$_=[" . ($o{$_} // 'u') . "]" } sort keys %o),
          " argv=[@ARGV]\n";
}
run(['-a', 'x', '-b', '2'], qw(a=s b=i));
run(['--name', '--count', '-z'], qw(name:s count:i z));
run(['--name=', '--count=7'], qw(name:s count:i));
run(['--name', 'val', 'tail'], qw(name:s));
run(['--quiet', '--noverbose'], qw(quiet! verbose!));
my @specs = ('alpha|A=s', 'beta');
run(['-A', 'one', '--beta'], @specs);
@ARGV = ('-V');
my ($v, $V);
GetOptions('v' => \$v, 'f=s' => \my $f, 'V' => \$V) or print "failed\n";
print "v=", $v // 'u', " V=", $V // 'u', "\n";
@ARGV = ('--x');
GetOptions('x' => \my $x1, 'X' => \my $x2, 'q!' => \my $q, 'noq' => \my $nq);
print "x1=", $x1 // 'u', " x2=", $x2 // 'u', "\n";
Getopt::Long::Configure('no_ignore_case');
@ARGV = ('-V');
($v, $V) = ();
GetOptions('v' => \$v, 'V' => \$V);
print "v=", $v // 'u', " V=", $V // 'u', "\n";
