#include "mcpserver.h"

namespace hxidm::api {

namespace {
QJsonObject str(const char *description) { return {{"type", "string"}, {"description", description}}; }
QJsonObject boolean(const char *description) { return {{"type", "boolean"}, {"description", description}}; }
QJsonObject integer(const char *description) { return {{"type", "integer"}, {"description", description}}; }

QJsonObject schema(QJsonObject props = {}, QStringList required = {})
{
    QJsonObject s{{"type", "object"}, {"properties", props}, {"additionalProperties", false}};
    if (!required.isEmpty())
        s.insert("required", QJsonArray::fromStringList(required));
    return s;
}

QJsonObject tool(const char *name, const char *description, QJsonObject inputSchema)
{
    return {{"name", name}, {"description", description}, {"inputSchema", inputSchema}};
}

QJsonObject taskIdOnly() { return schema({{"taskId", str("Task id from download_list.")}}, {"taskId"}); }
} // namespace

QJsonArray mcpToolDefinitions()
{
    const QJsonObject states{{"type", "string"},
                             {"enum", QJsonArray{"queued", "resolving", "selecting", "downloading", "paused",
                                                 "seeding", "verifying", "completed", "failed"}},
                             {"description", "Only return tasks in this state."}};
    return {
        tool("download_add", "Create a download task (HTTP/HTTPS, FTP, magnet, BitTorrent, HLS/DASH). Returns the new task ids.",
             schema({{"url", str("URL, magnet link or .torrent path.")},
                     {"saveDir", str("Directory to save into; default download directory when omitted.")},
                     {"fileName", str("File name; the engine picks one when omitted.")},
                     {"queue", str("Named queue; default \"default\".")},
                     {"referer", str("Referer header.")},
                     {"cookie", str("Cookie header.")},
                     {"autoSelect", boolean("Default true: every file / best variant, the download starts at once. Set false to choose via download_selection_list / download_selection_resolve.")}},
                    {"url"})),
        tool("download_list", "List tasks with progress, speed and state; optional state filter.",
             schema({{"state", states}})),
        tool("download_get", "Return one task and its pendingSelection (null when no choice is pending).", taskIdOnly()),
        tool("download_selection_list", "List pending choices (torrent files, HLS variants), optionally for one task.",
             schema({{"taskId", str("Only this task.")}})),
        tool("download_selection_resolve",
             "Answer a pending choice. Use fileIndices for torrent files (omit or [] for all) or optionIndex for variants. Returns { resolved: requestId }.",
             schema({{"taskId", str("Task id.")},
                     {"requestId", str("requestId from the pending selection.")},
                     {"optionIndex", integer("Variant index from options[].index.")},
                     {"fileIndices", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}},
                                                 {"description", "File indices from files[].index."}}}},
                    {"taskId"})),
        tool("download_pause", "Pause one task.", taskIdOnly()),
        tool("download_resume", "Resume (start) one task.", taskIdOnly()),
        tool("download_pause_all", "Pause all tasks.", schema()),
        tool("download_resume_all", "Resume all tasks.", schema()),
        tool("download_remove", "Remove a task, optionally deleting downloaded files.",
             schema({{"taskId", str("Task id.")}, {"deleteFiles", boolean("Also delete files. Default false.")}},
                    {"taskId"})),
        tool("queue_list", "List named queues and their configuration.", schema()),
        tool("queue_update", "Create or change a named queue.",
             schema({{"name", str("Queue name.")},
                     {"maxActive", integer("Concurrent downloads, >= 1.")},
                     {"speedLimit", integer("Bytes per second, 0 = unlimited.")},
                     {"scheduleCron", str("Cron expression to start the queue; empty = always.")},
                     {"stopCron", str("Cron expression to stop the queue.")}},
                    {"name"})),
        tool("stats_get", "Global download/upload speed, task counts and limits.", schema()),
        tool("engine_list", "List protocol engines and their URL schemes.", schema()),
        tool("plugin_list", "List installed plugins.", schema()),
    };
}

} // namespace hxidm::api
