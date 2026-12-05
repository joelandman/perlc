# D301: native code values in depth, plus return NATIVE(...) in list context
use strict; use warnings;
use POSIX qw(floor ceil fmod strftime);
use List::Util qw(uniq reduce shuffle);
use File::Basename qw(fileparse basename dirname);
use Scalar::Util qw(reftype looks_like_number);
use MIME::Base64 ();
my %ops = (floor => \&floor, ceil => \&ceil, fmod => \&POSIX::fmod);
for my $k (sort keys %ops) {
    my @a = $k eq 'fmod' ? (10, 3) : (-2.5);
    print "$k: ", $ops{$k}->(@a), "\n";
}
my @u = (\&uniq)->(1, 1, 2, 3, 3, 3);
print "uniq list: @u\n";
my $n = (\&uniq)->(1, 1, 2);
print "uniq scalar: $n\n";
my ($name, $dir, $suf) = (\&fileparse)->("/tmp/x/file.txt", ".txt");
print "fileparse: $name $dir $suf\n";
sub apply { my ($fn, @args) = @_; return $fn->(@args) }
print "apply: ", apply(\&basename, "/a/b/c.pl"), " ", apply(\&dirname, "/a/b/c.pl"), "\n";
print "ll: ", join(",", map { (\&looks_like_number)->($_) ? 1 : 0 } qw(1 x 2.5 -3e2 abc)), "\n";
print "reftype: ", join(",", map { (\&reftype)->($_) } [], {}, \1, sub {}), "\n";
my $enc = \&MIME::Base64::encode_base64;
print "b64: ", $enc->("hello", ""), "\n";
print "strftime: ", (\&strftime)->("%Y-%m-%d", 0, 0, 0, 1, 0, 100), "\n";
my @refs = (\&floor, \&ceil);
print "loop: ", join(" ", map { my $f = $_; map { $f->($_) } 1.5, -1.5 } @refs), "\n";
print "eq: ", (\&floor == \&POSIX::floor ? "y" : "n"), " ", (\&floor == \&ceil ? "y" : "n"), "\n";
print "can-defined: ", (defined(&{ main->can('ceil') }) ? 1 : 0), "\n";
package Shape;
use List::Util qw(max);
sub new { bless { s => [3, 7, 5] }, shift }
sub biggest { my $s = shift; my $m = $s->can('max'); return $m->(@{ $s->{s} }) }
package main;
print "method can: ", Shape->new->biggest, "\n";
my $cnt = 0;
my @three = map { $cnt++; (\&POSIX::floor)->($_ / 2) } 1 .. 6;
print "map: @three ($cnt)\n";

package main;
sub w1 { return List::Util::uniq(@_) }
sub w2 { return List::Util::uniq(@_) if @_ == 6; return 0 }
sub w3 { return File::Basename::fileparse($_[0], $_[1]) }
sub w4 { return POSIX::strftime(@_) }
my @a = w1(1,1,2,3); print "@a\n";
@a = w2(1,1,2,3,3,3); print "@a\n";
@a = w3("/tmp/x/file.txt", ".txt"); print "@a\n";
print w4("%Y-%m-%d", 0, 0, 0, 1, 0, 100), "\n";
my @b = List::Util::uniq(1,1,2); print "@b\n";
my @args = ("%Y", 0,0,0,1,0,100); print POSIX::strftime(@args), "\n";
print POSIX::strftime("%Y", gmtime(0)), "\n";
sub w5 { List::Util::uniq(@_) }
my @c = w5(4,4,5); print "@c\n"; my $s = w5(4,4,5); print "$s\n";
sub w6 { return POSIX::floor($_[0]) } my @d = w6(3.7); print "@d ", scalar(w6(-0.5)), "\n";
