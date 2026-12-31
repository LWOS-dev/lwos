/* Only used by lwIP netif_find for a decimal interface number. */
static inline int atoi(const char *s) {
    unsigned n = 0;
    while (*s >= '0' && *s <= '9' && n < 256)
        n = 10 * n + *s++ - '0';
    return (int)n;
}
