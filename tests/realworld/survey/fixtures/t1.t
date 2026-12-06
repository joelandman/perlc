use Test::More tests => 3;
ok(1, 'one'); is(2, 2, 'two'); like("abc", qr/b/, 'three');
