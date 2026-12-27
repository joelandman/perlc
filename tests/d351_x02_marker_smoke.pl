# D351: a real 0x02 byte produced by an escape (\x02, \x{2}, octal \002)
# collided with the D51 escaped-literal marker (\x02) that the lexer puts in
# front of a literal \$ / \@ / \{ / \[ / \- / \: for parseStringInterp.  The
# scanner consumed the real byte as a marker and dropped it, so
# "\x01\x02\x03" lost its 0x02 (perl: [1,2,3], perlc: [1,3]); worse, a real
# 0x02 immediately before an interpolation trigger suppressed the trigger —
# "\x02\$y" both lost the byte AND read $y as an interpolation (undef).  Fixed
# in the lexer's putCode: a real 0x02 is now encoded as marker + self
# ([0x02,0x02]), which the scanner's "emit the next byte literally" rule
# decodes back to one 0x02 and rescans anything after it fresh.
#
# Observed through unpack("C*", ...) — printing the bytes directly would put
# control characters in the harness's diff.  Every value printed is defined
# (an undef would warn under perl and not under perlc).
use strict;
use warnings;

my $x = "Z";
my $y = "Y";

# 1. the reported repro: 0x02 between two other escape bytes
my $s = "\x01\x02\x03";
print "1a ", join(" ", unpack("C*", $s)), " len=", length($s), "\n";

# 2. 0x02 alone (was accidentally kept: the marker at the buffer end had no
#    following byte to eat) and doubled
print "2a ", join(" ", unpack("C*", "\x02")), "\n";
print "2b ", join(" ", unpack("C*", "\x02\x02")), "\n";

# 3. a real 0x02 before a real interpolation trigger: the trigger must still
#    interpolate (pre-fix the pair was marker+$x and $x never ran)
print "3a ", join(" ", unpack("C*", "\x02a$x b")), "\n";

# 4. a real 0x02 before an ESCAPED sigil: the \$ stays literal (pre-fix the
#    marker ate the second 0x02 and the $ became a live trigger)
print "4a ", join(" ", unpack("C*", "\x02\$y")), "\n";

# 5. octal and brace-hex forms produce the same byte through the same putCode
print "5a ", join(" ", unpack("C*", "\002\001")), "\n";
print "5b ", join(" ", unpack("C*", "\x{2}")), "\n";

# 6. D51 regression: escaped sigils are still literal, unescaped ones still
#    interpolate, and a literal backslash before a live $ still interpolates
print "6a ", "\$y", "\n";      # escaped sigil: literal $y
print "6b ", "\\$y", "\n";     # literal backslash + live $y: \Y
print "6c ", "\\\$y", "\n";    # literal backslash + escaped sigil: \$y

# 7. the escape-built string equals the runtime-built one
print "7 ", (chr(2) eq "\x02" ? "eq" : "NE"), "\n";