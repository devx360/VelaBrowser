// Compile-only: the platform emutls runtime is deliberately not supplied here.
thread_local int tls_counter = 7;
extern "C" int tls_increment() { return ++tls_counter; }
