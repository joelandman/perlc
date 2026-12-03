# print / say / printf after select() write everything to the selected
# handle (D299: say's newline went to STDOUT), and their temporaries are
# freed (see tests/leak_temps_*).
use feature 'say';
my $out = '';
open(my $fh, '>', \$out) or die;
my $old = select($fh);
say "one"; print "two\n"; printf "%s\n", "three";
select($old);
close $fh;
print "captured: ", join("|", split /\n/, $out), "\n";
