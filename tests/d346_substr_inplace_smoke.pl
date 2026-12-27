# D346: the 4-arg form of substr — substr($str, OFFSET, LEN, REPLACEMENT) —
# replaces in place and returns the REMOVED substring.  When the subject is
# a container element (a hashref element reached with ->, a named hash
# element, or an array element), perlc must write the replacement back into
# that element, not into a temporary copy.  The real shape this came from
# is Mojo::Headers::parse, which strips a header line out of a buffer with
#   my $line = substr $h->{buffer}, 0, $len, '';
# and relies on $h->{buffer} shrinking.  Before the fix the arrow-deref
# hash-element subject was not resolved as an lvalue, so the buffer never
# changed (and the removed text was lost).
use strict;
use warnings;

# the real Mojo shape: 4-arg substr rvalue into a hashref element
my $h = { buffer => "Host: x\r\nContent-Length: 5\r\n\r\n" };
my $line = substr $h->{buffer}, 0, 9, '';
print "1 line=[$line]\n";
print "2 buf=[$h->{buffer}]\n";
print "3 buf_len=", length($h->{buffer}), "\n";

# array element subject
my @a = ("Host: x\r\nContent-Length: 5\r\n\r\n");
my $line2 = substr $a[0], 0, 9, '';
print "4 line2=[$line2]\n";
print "5 a0=[$a[0]]\n";

# plain lexical subject (control — this always worked)
my $buf = "Host: x\r\nContent-Length: 5\r\n\r\n";
my $line3 = substr $buf, 0, 9, '';
print "6 line3=[$line3]\n";
print "7 buf3=[$buf]\n";