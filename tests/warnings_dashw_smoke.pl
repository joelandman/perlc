#!/usr/bin/perl -w
# `-w` on the #! line turns on warnings everywhere (D299d); `no warnings`
# still turns them off lexically.
my $x;
my $s = "a" . $x;
my $n = "4 cats" + 1;
{ no warnings; $s = "b" . $x; }
sub f { return "in f " . $_[0] } f(undef);
print "$n\n";
