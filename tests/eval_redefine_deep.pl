# Redefinition through string eval (D290): interpolated and constant
# strings, a sub that closes over the defining sub's lexicals, a
# package-qualified name, a method looked up through @ISA, and a sub that
# first came from a plain definition at compile time.
use strict;
use warnings;
no warnings 'redefine';

my $n = 0;
sub mk { my $tag = shift; eval q{ sub tagged { "$tag:" . ++$n } $n += 10; 1 } or die $@ }
mk("a"); print tagged(), "\n";
mk("b"); print tagged(), "\n";

sub qual { my $v = shift; eval "sub Other::name { '$v' } 1" or die $@ }
qual("one"); print Other::name(), "\n";
qual("two"); print Other::name(), "\n";

package Base;
sub new { bless {}, shift }
sub speak { "base" }
package Kid;
our @ISA = ('Base');
package main;
my $k = Kid->new;
print $k->speak, "\n";
eval q{ sub Kid::speak { "kid v1" } 1 } or die $@;
print $k->speak, "\n";
eval q{ sub Kid::speak { "kid v2" } 1 } or die $@;
print $k->speak, "\n";

for my $i (1 .. 3) {
    eval "sub step { $i * 100 } 1" or die $@;
    print "step ", step(), "\n";
}
