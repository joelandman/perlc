# D330 deep: the Prefork shape — pipe() attaching to a blessed object's
# hash cells; the two cells must hold DIFFERENT handles (the bug gave both
# ends the same fd); and several sequential pipes.
use strict; use warnings;

package D330Obj;
sub new { my $c = shift; return bless { reader => undef, writer => undef }, $c }
package main;

my $o = D330Obj->new;
pipe($o->{reader}, $o->{writer});
syswrite($o->{writer}, "msg");
my $buf;
my $n = sysread($o->{reader}, $buf, 10);
print "1 obj n=$n buf=[$buf]\n";

# closing the writer end makes the reader hit EOF (distinct handles)
close $o->{writer};
my $n2 = sysread($o->{reader}, $buf, 10);
print "2 after-close n2=", (defined $n2 ? $n2 : "undef"), " buf=[$buf]\n";
close $o->{reader};

# several sequential pipes, each with its own payload
my $total = 0;
for my $i (1 .. 3) {
    my %h;
    pipe($h{r}, $h{w});
    syswrite($h{w}, "p$i");
    my $b;
    my $rn = sysread($h{r}, $b, 10);
    $total += $rn;
    close $h{r};
    close $h{w};
}
print "3 sequential-total=$total\n";