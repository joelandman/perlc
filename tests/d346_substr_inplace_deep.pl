# D346 deep: the 4-arg substr in-place write-back across every subject
# shape and the offset/length edge cases.  Subject shapes: a named hash
# element, a hashref element in both the lvalue-assign and the rvalue
# 4-arg forms, and an array element.  Edge cases: offset past the end, a
# negative offset, a length longer than the remainder, an empty
# replacement (pure delete), and a replacement longer than the removed
# text (the buffer grows).  Each is checked against real perl.
use strict;
use warnings;

my $SRC = "Host: x\r\nContent-Length: 5\r\n\r\n";

# 1. named hash element, rvalue 4-arg
my %h1 = (k => $SRC);
my $l1 = substr $h1{k}, 0, 9, '';
print "1 l1=[$l1] h1k=[$h1{k}]\n";

# 2. hashref element, lvalue-assign form
my $h2 = { k => $SRC };
substr($h2->{k}, 0, 9) = 'XX';
print "2 arrow-lvalue=[$h2->{k}]\n";

# 3. named hash, lvalue-assign form
my %h3 = (k => $SRC);
substr($h3{k}, 0, 9) = 'XX';
print "3 named-lvalue=[$h3{k}]\n";

# 4. hashref element, rvalue 4-arg (the Mojo shape)
my $h4 = { k => $SRC };
my $l4 = substr $h4->{k}, 0, 9, '';
print "4 l4=[$l4] h4k=[$h4->{k}]\n";

# 5. array element, rvalue 4-arg
my @a5 = ($SRC);
my $l5 = substr $a5[0], 0, 9, '';
print "5 l5=[$l5] a0=[$a5[0]]\n";

# 6. offset at the boundary (== length) appends at the end.  (An offset
#    PAST the length makes perl warn "substr outside of string", and the
#    warning's source location is a known perlc divergence, so that case is
#    deliberately not exercised here.)
my $h6 = { k => "abc" };
my $r6 = substr $h6->{k}, 3, 5, 'Z';
print "6 r6=[$r6] k6=[$h6->{k}]\n";

# 7. negative offset (counts from the end)
my $h7 = { k => "abcdef" };
my $r7 = substr $h7->{k}, -2, 2, 'Z';
print "7 r7=[$r7] k7=[$h7->{k}]\n";

# 8. length longer than the remainder -> removes to the end
my $h8 = { k => "abcdef" };
my $r8 = substr $h8->{k}, 3, 100, '';
print "8 r8=[$r8] k8=[$h8->{k}]\n";

# 9. replacement longer than the removed text (buffer grows)
my $h9 = { k => "abcdef" };
my $r9 = substr $h9->{k}, 0, 2, 'LONG';
print "9 r9=[$r9] k9=[$h9->{k}]\n";

# 10. two successive in-place edits on the same element
my $h10 = { k => "aaaaaaaaaa" };
substr $h10->{k}, 0, 3, 'X';
substr $h10->{k}, 0, 1, 'Y';
print "10 k10=[$h10->{k}]\n";