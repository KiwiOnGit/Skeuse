/* Dev tool: skeuse_np name: posts a Darwin notification. */
extern int notify_post(const char *);
int main(int c, char **v) { return c > 1 ? notify_post(v[1]) : 2; }
