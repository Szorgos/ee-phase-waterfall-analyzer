/**
 * A natív ablakok bezárásának állapotkezelője (aq_window_close.hpp), ablak nélkül. A valódi linuxos ablakkal:
 * tests/live/window_close_live.py.
 */
#include <cstdio>
#include <string>

#include "aq_window_close.hpp"

using aq_window_close::Controller;
using Action = Controller::Action;

static int g_fail = 0;
static void check(bool cond, const char* what) {
    std::printf("  [%s] %s\n", cond ? "OK" : "HIBA", what);
    if (!cond) ++g_fail;
}

int main() {
    {
        Controller c;
        check(c.request() == Action::ask, "az első bezárás kérdez");
        c.answered();
        check(!c.expired(c.ticket()), "jelzett lapnál a határidő nem zár");
        check(c.request() == Action::ask, "elveszett válasz után az újabb bezárás újra kérdez");
        check(c.expired(c.ticket()) && c.request() == Action::close, "ha arra nem jelez, az ablak zárul");
    }
    {
        Controller c;
        c.request();
        const int first = c.ticket();
        check(c.request() == Action::wait && c.ticket() == first, "a sietős kattintás nem tolja ki a határidőt");
        c.answered();
        c.request();
        check(!c.expired(first), "a korábbi kérdés határideje nem zárja be az ablakot");
        c.answered();
        check(!c.expired(c.ticket()), "az új kérdésre jelzett a lap");
        c.allow();
        check(c.request() == Action::close, "a válasz után az ablak zárul");
    }
    {   // kilépés a tálcáról
        Controller c;
        c.request();
        const int question = c.ticket();
        c.answered();
        check(c.exit() == Action::ask && c.ticket() != question, "kilépés a tálcáról: a látszó kérdés mellett is szól a lapnak");
        c.answered();
        check(c.exit() == Action::wait && c.request() == Action::wait, "kilépés közben az ismételt kérés vár");
        check(!c.expired(question) && c.expired(c.ticket()), "a határidő végén az ablak a lap jelzése után is zárul");
        check(c.request() == Action::close && c.exit() == Action::close, "utána minden kérés zár");
    }
    using aq_window_close::askScript;
    using aq_window_close::Engine;
    check(std::string(askScript(Engine::running)).find("aqRequestClose(true)") != std::string::npos &&
              std::string(askScript(Engine::stopped)).find("aqRequestClose(false)") != std::string::npos &&
              std::string(askScript(Engine::exiting)).find("aqRequestClose('exiting')") != std::string::npos,
          "a lap megtudja, fut-e a motor, vagy épp kilép");

    std::printf("\n%s (%d hiba)\n", g_fail ? "SIKERTELEN" : "MINDEN TESZT SIKERES", g_fail);
    return g_fail ? 1 : 0;
}
