/**
 * @file eq_double_cascade_kernel.inl
 * @brief A csővezetékes sztereó kaszkád. Az eq_double_cascade.cpp kétszer szúrja be: egyszer az alap utasításkészletre
 *        (AQ_EQ_TARGET üres), egyszer AVX-re (AQ_EQ_TARGET a függvényenkénti célattribútum), külön névtérben.
 *
 * A „T” az utat írja le: T::V a regiszter, T::kSections az egy regiszterben lévő egymást követő szakaszok száma (W).
 * A regiszter sávjai: [bal, jobb] szakaszonként, vagyis W = 2-nél [bal j, jobb j, bal j + 1, jobb j + 1].
 */

/**
 * A csővezeték g + 1 regiszternyi szakasza. Egymásba ágyazott struktúra, nem tömb: így a fordító minden értéket
 * regiszterben tarthat (tömbbel a kimenetek a memórián mentek át, és az AVX-út 1,3-szor lassabb volt).
 */
template <class T, size_t g>
struct Chain {
    using V = typename T::V;
    static constexpr size_t W = T::kSections;
    struct Empty {};
    std::conditional_t<(g > 0), Chain<T, g - (g > 0)>, Empty> prev;
    V b0, b1, b2, a1, a2;
    V s0, s1;   // a szakaszok memóriája
    V y;        // a szakaszok legutóbbi kimenete

    /** Az s + g · W-edik szakasztól; a k-adik (s-től számolva) és a hiányzó csatorna sávja nulla. */
    AQ_EQ_TARGET AQ_EQ_INLINE void load(const Lane& l, const Lane& r, size_t s, size_t k) {
        static constexpr Section kNoSection{};
        static constexpr double kZero = 0.0;
        const Section* c[2 * W];
        const double *d0[2 * W], *d1[2 * W];
        for (size_t w = 0; w < 2 * W; ++w) {
            const Lane& ch = w % 2 ? r : l;
            const size_t j = g * W + w / 2;
            const bool on = j < k && ch.sec;
            c[w] = on ? &ch.sec[s + j] : &kNoSection;
            d0[w] = on ? &ch.d0[s + j] : &kZero;
            d1[w] = on ? &ch.d1[s + j] : &kZero;
        }
        b0 = T::coef(c, &Section::b0);
        b1 = T::coef(c, &Section::b1);
        b2 = T::coef(c, &Section::b2);
        a1 = T::coef(c, &Section::a1);
        a2 = T::coef(c, &Section::a2);
        s0 = T::gather(d0);
        s1 = T::gather(d1);
        y = T::zero();
        if constexpr (g > 0) prev.load(l, r, s, k);
    }

    AQ_EQ_TARGET AQ_EQ_INLINE void save(const Lane& l, const Lane& r, size_t s, size_t k) const {
        double unused = 0.0;
        double *d0[2 * W], *d1[2 * W];
        for (size_t w = 0; w < 2 * W; ++w) {
            const Lane& ch = w % 2 ? r : l;
            const size_t j = g * W + w / 2;
            const bool on = j < k && ch.sec;
            d0[w] = on ? &ch.d0[s + j] : &unused;
            d1[w] = on ? &ch.d1[s + j] : &unused;
        }
        T::scatter(s0, d0);
        T::scatter(s1, d1);
        if constexpr (g > 0) prev.save(l, r, s, k);
    }

    /** Egy lépés, csökkenő sorrendben: minden szakasz az előző szakasz előző lépésbeli kimenetét kapja. */
    AQ_EQ_TARGET AQ_EQ_INLINE void step(const double* x) {
        V in;
        if constexpr (g > 0) in = T::shift(prev.y, y);
        else in = T::first(x, y);
        y = b0 * in + s0;
        s0 = (b1 * in + a1 * y) + s1;
        s1 = b2 * in + a2 * y;
        if constexpr (g > 0) prev.step(x);
    }

    /** Lépés, amelyben csak a lo … hi szakasz dolgozik (fel- és lefutás): a többi memóriája változatlan. */
    AQ_EQ_TARGET AQ_EQ_INLINE void maskedStep(const double* x, size_t lo, size_t hi) {
        const V o0 = s0, o1 = s1;
        V in;
        if constexpr (g > 0) in = T::shift(prev.y, y);
        else in = T::first(x, y);
        y = b0 * in + s0;
        const size_t j = g * W, k = j + W - 1;   // a regiszter első és utolsó szakasza
        const bool a = j >= lo && j <= hi, b = k >= lo && k <= hi;
        s0 = T::select(o0, (b1 * in + a1 * y) + o1, a, b);
        s1 = T::select(o1, b2 * in + a2 * y, a, b);
        if constexpr (g > 0) prev.maskedStep(x, lo, hi);
    }
};

/**
 * K egymást követő szakasz (s … s + K − 1) mindkét csatornán, helyben az x m darab [bal, jobb] mintapárján. A t-edik
 * lépésben a j-edik szakasz a t − j-edik mintát számolja, ezért egy lépésen belül minden szakasz független a többitől.
 * Bármekkora m >= 1 jó (m < K-nál a fel- és a lefutás átfed). A hiányzó csatorna és a páratlan K-nál üresen maradó sáv
 * nullákkal számol, az eredménye sehová nem kerül.
 */
template <class T, size_t K>
AQ_EQ_TARGET AQ_EQ_NOINLINE void cascade(const Lane& l, const Lane& r, size_t s, double* x, size_t m) {
    constexpr size_t W = T::kSections, kLast = (K - 1) % W;
    static constexpr double kZeros[2] = {};
    Chain<T, (K - 1) / W> q;
    q.load(l, r, s, K);

    size_t t = 0;
    for (; t + 1 < K; ++t)   // felfutás
        q.maskedStep(t < m ? &x[2 * t] : kZeros, t < m ? 0 : t - m + 1, t);
    // Teljes lépések; az utolsó szakasz a t − (K − 1)-edik mintát írja vissza (azt a bemenetet már mind felhasználta)
    for (; t < m; ++t) {
        q.step(&x[2 * t]);
        T::template store<kLast>(&x[2 * (t - (K - 1))], q.y);
    }
    for (; t < m + K - 1; ++t) {   // lefutás
        q.maskedStep(kZeros, t - m + 1, K - 1);
        T::template store<kLast>(&x[2 * (t - (K - 1))], q.y);
    }
    q.save(l, r, s, K);
}

/** A k (1 … K) szakaszos változat hívása. */
template <class T, size_t K>
AQ_EQ_TARGET void dispatch(size_t k, const Lane& l, const Lane& r, size_t s, double* x, size_t m) {
    if (k == K) {
        cascade<T, K>(l, r, s, x, m);
        return;
    }
    if constexpr (K > 1) dispatch<T, K - 1>(k, l, r, s, x, m);
}

/**
 * Az s … e − 1 szakasz. Négy regiszternyi szakasz fut együtt (ennyi mellett a számolás már nem az előző minta
 * eredményére vár); a végén a maradék legfeljebb hat regiszternyi, hogy ne maradjon egy-két magányos, lassú szakasz.
 */
template <class T>
AQ_EQ_TARGET void range(const Lane& l, const Lane& r, size_t s, size_t e, double* x, size_t m) {
    constexpr size_t kGroup = 4 * T::kSections, kMax = 6 * T::kSections;
    while (s < e) {
        const size_t k = e - s > kMax ? kGroup : e - s;
        dispatch<T, kMax>(k, l, r, s, x, m);
        s += k;
    }
}
