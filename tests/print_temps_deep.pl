# D299: print/say/printf forms whose temporaries are now freed; output
# must be unchanged.
use feature 'say';
sub f { return "v$_[0]" }
sub lst { return ("a", "b") }
my $buf = '';
open(my $fh, '>', \$buf) or die;
sub handle { return $fh }
my $n = 3;
print "$n\n";
say "s$n";
print f($n), "\n";
print lst(), "\n";
print {handle()} "brace $n\n";
print {$fh} f($n), "\n";
say {handle()} "say brace";
printf "%03d|%s\n", $n, f($n);
printf {handle()} "%s-%s\n", lst();
printf $fh "%d\n", 42;
my $old = select($fh);
say "selected say"; print "selected print\n"; printf "%s\n", "selected printf";
my $back = select($old);
print "back is fh: ", ($back == $fh ? "yes" : "no"), "\n";
my @m = "x1y2" =~ /(\d)/g;
print "@m ", scalar(split(/,/, "a,b,c")), " ", substr("hello$n", 1, 3), " ", index("abc$n", "c"), "\n";
close $fh;
print "buf:\n$buf";

# open(my $fh) at file scope is the lexical a named sub sees (D299), and
# print <$fh> prints every line
my $mem = '';
open(my $log, '>', \$mem) or die;
sub logit { print $log "L: @_\n" }
sub log_handle { return $log }
logit("one"); logit("two");
my $lh = log_handle(); print $lh "via returned handle\n";
print {log_handle()} "via brace call\n";
close $log;
open(my $rd, '<', \$mem) or die;
print <$rd>;
close $rd;
open(my $rd2, '<', \$mem) or die;
my @lines = <$rd2>;
print scalar(@lines), " lines\n";
