# D347: the wantarray context stack must not be silently truncated.
#
# It used to be a fixed [64] whose push DROPPED the entry once the depth
# hit the cap, while the matching pop still decremented the depth.  Any
# call graph nested deeper than 64 therefore left the stack misaligned,
# and perl_array_to_list_return / perl_wantarray read the wrong context:
# a list-context sub return collapsed to its last element.  A Mojolicious
# render (Controller::render -> Renderer::render -> encode_json, 80+ frames
# deep) hit exactly this, so `render(json => {...})` came back as the
# bare string 'json' instead of the (json, 'json') pair.
#
# Here a list-context call is made while the stack is already saturated
# (>64 deep) with scalar-context frames.  `my @r = listret()` forces list
# context, so @r must hold BOTH elements; the corrupted stack kept one.
use strict;
use warnings;
no warnings 'recursion';

sub listret { return ("a", "b"); }

sub deep {
    my ($n) = @_;
    if ($n <= 0) {
        my @r = listret();          # list-context call, 80 scalar-frames deep
        print "inner count=", scalar(@r), " vals=", join(",", @r), "\n";
        return 0;
    }
    my $x = deep($n - 1);           # scalar-context frame -> pushes ctx 0
    return $x;
}

deep(80);