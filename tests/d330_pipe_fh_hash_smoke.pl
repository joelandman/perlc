# D330: pipe/socket/sysopen attach the new FILE* to their variable
# argument IN PLACE. emitExpr on a hash/array element yields the element's
# VALUE (a missing key is a shared undef singleton), so without in-place
# attachment both pipe ends landed on ONE cell and the container never saw
# either handle (Mojo::Server::Prefork's pipe($self->{reader},
# $self->{writer}) gave both ends the same fd).
use strict; use warnings;

my %h;
pipe($h{r}, $h{w});
syswrite($h{w}, "abc");
my $buf;
my $n = sysread($h{r}, $buf, 10);
print "1 n=$n buf=[$buf]\n";
close $h{w};
my $n2 = sysread($h{r}, $buf, 10);
print "2 n2=", (defined $n2 ? $n2 : "undef"), " buf=[$buf]\n";
close $h{r};

# array-element ends
my @a;
pipe($a[0], $a[1]);
syswrite($a[1], "xyz");
my $n3 = sysread($a[0], $buf, 10);
print "3 n3=$n3 buf=[$buf]\n";
close $a[0];
close $a[1];