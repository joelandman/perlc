# Scalar tie: read-modify-write ops, subs, closures, loops, untie/DESTROY.
package Log;
my $n = 0;
sub TIESCALAR { my ($c, $v) = @_; print "TIESCALAR($v)\n"; return bless { v => $v }, $c }
sub FETCH { my $s = shift; $n++; print "FETCH#$n\n"; return $s->{v} }
sub STORE { my ($s, $v) = @_; print "STORE($v)\n"; $s->{v} = $v }
sub UNTIE { print "UNTIE\n" }
sub DESTROY { print "DESTROY\n" }

package Counter;
sub TIESCALAR { my $c = shift; my $i = 0; return bless \$i, $c }
sub FETCH { my $s = shift; return $$s++ }
sub STORE { my ($s, $v) = @_; $$s = $v }

package main;

my $s = 1;
my $obj = tie $s, 'Log', 3;
print "obj=", ref($obj), "\n";
my $y = $s; print "y=$y\n";
$s = 7;
print "s=$s\n";
$s++;
$s .= "x";
$s += 0 if 0;
my $z = $s . "!"; print "z=$z\n";
print "len=", length($s), "\n";
print "interp=[$s]\n";
undef $obj;
untie $s;
print "untied=$s\n";
$s = 2; print "plain=$s\n";

# tie my, inside a sub, numeric use (no unboxing)
sub counted {
    tie my $c, 'Counter';
    my @seen;
    for (1 .. 4) { push @seen, $c }
    my $sum = $c + $c;
    $c = 10;
    my $after = $c;
    return "seen=@seen sum=$sum after=$after";
}
print counted(), "\n";

# closure over a tied scalar
tie my $t, 'Counter';
my $get = sub { return $t };
print "closure=", $get->(), ",", $get->(), ",", $get->(), "\n";
$t = 100;
print "reset=", $get->(), "\n";

# tied scalar as a sub argument and in a condition
sub show { my ($v) = @_; return "arg=$v" }
print show($t), "\n";
print "cond=", ($t > 50 ? "big" : "small"), "\n";
untie $t;
print "t_untied=", (defined tied $t ? "tied" : "untied"), "\n";

# re-tie replaces the object
my $r;
tie $r, 'Counter';
my $first = $r;
tie $r, 'Counter';
print "retie=$first,$r\n";
untie $r;
print "deep_done\n";
