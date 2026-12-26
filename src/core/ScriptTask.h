#pragma once
#include <string>

// A script of Summit's own that changes a page runs in a task of its own.
namespace summit {

// The body of an async function (the engines' call for one) that runs the
// statements and answers the value of the expression, both in a task of their
// own: after the call that started them has ended, and with nothing of that
// call left. A message brings the task about, not a timer, which a page in the
// background waits long for. The function fails if the statements or the
// expression throw.
inline std::string ScriptInOwnTask(const std::string& statements, const std::string& expression)
{
    return "return await new Promise((done, failed) => { const { port1, port2 } = new MessageChannel(); port1.onmessage = () => {"
           " port1.close(); try {\n" + statements + "\ndone(" + expression + "\n); } catch (error) { failed(error); } };"
           " port2.postMessage(null); });";
}

} // namespace summit
