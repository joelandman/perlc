# $| = 1 makes the selected handle flush after every print, so STDOUT and
# STDERR interleave in program order when both go to one file.
$| = 1;
print "out 1\n";
print STDERR "err 1\n";
print "out 2\n";
printf "%s\n", "out 3";
print STDERR "err 2\n";
print "value of \$| is $|\n";
