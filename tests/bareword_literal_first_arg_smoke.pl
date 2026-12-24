# Bareword call with a LITERAL first argument to a *defined* sub —
# e.g. Mojolicious route verbs `get '/x' => sub {...}`. The route verb
# (get/post/...) is created at runtime via monkey_patch, so perlc cannot
# know it is defined at compile time and must DEFER to runtime instead of
# emitting a "String found where operator expected (Do you need to
# predeclare)" compile error.
#
# Before the fix, `get '/x' => sub {}` (literal-first-arg bareword call)
# was a hard compile error.

my @results;

sub get { my ($path, $cb) = @_; return "route: $path"; }
push @results, get '/pipeline' => sub { 1 };
push @results, get '/other', 'plain-args';
push @results, get 5;             # literal int first arg
push @results, get 3.5;           # literal float first arg

# a non-literal first arg is likewise fine (was already OK)
my $p = '/var';
push @results, get $p;

print join("\n", @results), "\n";
