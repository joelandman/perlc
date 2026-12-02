# A sub redefined by a later string eval is replaced: the latest definition
# wins even when the eval string also runs other statements (D290).
no warnings 'redefine';
my $count = 0;
sub define { my $v = shift; eval qq{sub answer { "$v" } \$count++; 1} or die $@ }
define("first");
print answer(), "\n";
define("second");
print answer(), "\n";
print "evals run: $count\n";
