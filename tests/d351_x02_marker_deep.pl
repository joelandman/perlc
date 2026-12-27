# D351 deep: the 0x02 marker-collision fix across every string form that
# reaches parseStringInterp — qq(...)/qq{...}, interpolating heredocs, qx{}
# and backticks (whose command text carries the real byte to the shell) —
# plus the non-interpolating forms that must NOT change (single quotes and
# q{} keep \x02 as four literal characters; they never reach the marker
# scan), and combined shapes: 0x02 before a ${...} block, before @arr,
# runs of the byte, other escapes around it, concatenation.  The s///
# replacement side is deliberately not covered: its escape table is a
# separate local copy (preprocessReplEscapes) that has no \x/\octal
# expansion at all — a pre-existing, unrelated gap.
#
# Bytes observed through unpack("C*", ...); every value printed is defined.
use strict;
use warnings;

my $y = "Y";
my @a = (1, 2);

# 1. qq forms share readString's escape set (and the qq{...} brace scanner)
print "1a ", join(" ", unpack("C*", qq(\x01\x02\x03))), "\n";
print "1b ", join(" ", unpack("C*", qq{\x01\x02\x03})), "\n";

# 2. interpolating heredoc: D154 processes its escapes through the same path
my $h = <<"EOT";
\x01\x02\x03
EOT
print "2a ", join(" ", unpack("C*", $h)), "\n";

# 3. qx: the escape expands before the shell sees the command; printf emits
#    the real byte, which we observe here
print "3a ", join(" ", unpack("C*", qx{printf \002})), "\n";
print "3b ", join(" ", unpack("C*", `printf \002`)), "\n";

# 4. non-interpolating forms pin: \x02 stays four literal characters
print "4a ", join(" ", unpack("C*", '\x02')), "\n";
print "4b ", join(" ", unpack("C*", q{\x02})), "\n";

# 5. 0x02 before other interpolation shapes
print "5a ", join(" ", unpack("C*", "\x02${y}")), "\n";
print "5b ", join(" ", unpack("C*", "\x02@a")), "\n";

# 6. runs and surroundings
print "6a ", join(" ", unpack("C*", "\x02\x02\x02")), "\n";
print "6b ", join(" ", unpack("C*", "a\x02b")), "\n";
print "6c ", join(" ", unpack("C*", "\t\x02\n")), "\n";
print "6d ", join(" ", unpack("C*", "\x02" . "\x02")), " len=", length("\x02" . "\x02"), "\n";

# 7. the byte survives inside a larger mixed string with live interpolation
my $mixed = "pre\x02mid $y post\x02end";
print "7a ", join(" ", unpack("C*", $mixed)), " len=", length($mixed), "\n";

# 8. a string built from chr() equals the escape-built one (runtime vs lexer)
print "8 ", ((chr(2) x 3) eq ("\x02" x 3)) ? "eq" : "NE", "\n";