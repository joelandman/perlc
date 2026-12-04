# D299c: the survey-only divergences: delete on a reference slice and a
# key/value slice, an unqualified package global, Getopt::Long bundling,
# a failed opendir's handle, Encode alias spellings.
use Getopt::Long;
use Encode;
my $hr = { x => 1, y => 2 }; my @d = delete @{$hr}{qw(x)}; print "@d ", scalar(keys %$hr), "\n";
package Foo; $VERSION = '1.07'; package main; print "$Foo::VERSION ", Foo->VERSION, "\n";
Getopt::Long::Configure("bundling"); @ARGV = ("-ab", "rest"); my ($a, $b); GetOptions("a" => \$a, "b" => \$b); print "$a$b @ARGV\n";
opendir(my $dh, "/no/such/dir"); print defined $dh ? "defined\n" : "undef\n";
print find_encoding("Latin-1")->name, " ", find_encoding("utf_8")->name, "\n";
