# D299h: smaller fixes: %{EXPR} = LIST autovivifies, keys %{{...}}, a sub
# returning keys in list context, piped open, ($x = EXPR) =~ s///,
# $main::0, "$?".
use strict;
use warnings;
my %h;
%{$h{p}} = map { $_ => 1 } ("a", "b");
print join(",", sort keys %{$h{p}}), " ", join(",", sort keys %{{x => 1, y => 2}}), "\n";
sub ks { keys %{$_[0]} }
my @k = sort(ks({m => 1, n => 2}));
print "@k ", scalar(my @c = ks({q => 1})), "\n";
open(my $fh, "echo piped |") or die; print <$fh>; close $fh;
open(my $g, "-|", "printf", "%s+%s\n", "list", "form") or die; print <$g>; close $g;
open(F, "sh -c 'exit 3' |") or die; close F; print "status $?\n";
(my $base = "/a/b/c.txt") =~ s{.*/}{};
($main::N = $0) =~ s{.*/}{};
print "$base $main::N\n";
