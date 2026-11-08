// SPDX-License-Identifier: LGPL-3.0-or-later
#include "cli.h"
#include "archive_service.h"
#include "engine_registry.h"
#include "format_registry.h"
#include "formatting.h"
#include <QFileInfo>
#include <QTextStream>

using namespace qa;

namespace {

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

QTextStream &err()
{
    static QTextStream s(stderr);
    return s;
}

Interaction headlessInteraction(const QString &password)
{
    Interaction ui;
    auto tries = std::make_shared<int>(0);
    ui.askPassword = [password, tries](const QString &name, bool) -> std::optional<QString> {
        if (password.isEmpty() || (*tries)++ > 0) {
            err() << name << (password.isEmpty() ? ": a password is required (use --password)" : ": the password is wrong")
                  << Qt::endl;
            return std::nullopt;
        }
        return password;
    };
    ui.askConflict = [](const ConflictInfo &) { return ConflictChoice::Skip; };
    return ui;
}

int listArchive(const QString &path, const QString &password)
{
    OperationContext ctx;
    ArchiveService service;
    const OpenResult r = service.open(path, ctx, headlessInteraction(password), password);
    if (!r.result.ok()) {
        err() << (r.result.message.contains(path) ? r.result.message : path + QStringLiteral(": ") + r.result.message) << Qt::endl;
        return 2;
    }
    const ArchiveInfo &info = r.listing.info;
    const FormatSpec *spec = FormatRegistry::instance().byId(info.formatId);
    out() << "Archive: " << path << "\nFormat:  " << (spec ? spec->name : info.formatName)
          << (r.detection.note.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(r.detection.note))
          << "\nBackend: " << EngineRegistry::instance().byId(r.engineId)->displayName()
          << "\nEntries: " << r.listing.entries.size()
          << (info.encryptedEntries ? "\nEncrypted: yes" : "") << (info.solid ? "\nSolid: yes" : "") << "\n\n";
    for (const ArchiveEntry &e : r.listing.entries) {
        out() << QStringLiteral("%1 %2 %3  %4%5%6\n")
                     .arg(e.isDir ? QStringLiteral("d") : e.isSymlink ? QStringLiteral("l") : QStringLiteral("-"))
                     .arg(e.isDir ? QString() : fmt::size(e.size), 10)
                     .arg(fmt::dateTime(e.modified), 16)
                     .arg(e.path, e.isDir ? QStringLiteral("/") : QString(),
                          e.isSymlink && !e.linkTarget.isEmpty() ? QStringLiteral(" -> ") + e.linkTarget : QString());
    }
    out().flush();
    return 0;
}

int testArchive(const QString &path, const QString &password)
{
    OperationContext ctx;
    ArchiveService service;
    const Interaction ui = headlessInteraction(password);
    const OpenResult r = service.open(path, ctx, ui, password);
    if (!r.result.ok()) {
        err() << (r.result.message.contains(path) ? r.result.message : path + QStringLiteral(": ") + r.result.message) << Qt::endl;
        return 2;
    }
    QString pw = r.password.isEmpty() ? password : r.password;
    const Result t = service.test({ r.listing.info.volumes.value(0, path), r.listing.info.formatId }, pw,
                                  r.listing.info.encryptedEntries, ctx, ui);
    if (!t.ok()) {
        err() << path << ": " << t.message << Qt::endl;
        if (!t.details.isEmpty())
            err() << t.details << Qt::endl;
        return 1;
    }
    out() << path << ": OK (" << r.listing.entries.size() << " entries)" << Qt::endl;
    return 0;
}

int printFormats()
{
    auto &registry = EngineRegistry::instance();
    out() << QStringLiteral("%1 %2 %3 %4\n").arg(QStringLiteral("FORMAT"), -10).arg(QStringLiteral("NAME"), -24)
                 .arg(QStringLiteral("READ"), -6).arg(QStringLiteral("WRITE"));
    for (const FormatSpec &f : FormatRegistry::instance().formats()) {
        QStringList readers, writers;
        for (Engine *e : registry.engines()) {
            if (!registry.isAvailable(e->id()))
                continue;
            const Capabilities c = e->capabilities(f.id);
            if (c.testFlag(Capability::List))
                readers << e->id();
            if (c.testFlag(Capability::Create))
                writers << e->id();
        }
        out() << QStringLiteral("%1 %2 %3 %4\n")
                     .arg(f.id, -10).arg(f.name, -24)
                     .arg(readers.isEmpty() ? QStringLiteral("-") : QStringLiteral("yes"), -6)
                     .arg(writers.isEmpty() ? QStringLiteral("-") : QStringLiteral("yes"))
              << QStringLiteral("           via %1%2\n")
                     .arg(readers.isEmpty() ? QStringLiteral("(no installed backend)") : readers.join(QStringLiteral(", ")),
                          writers.isEmpty() ? QString() : QStringLiteral("; writes with ") + writers.join(QStringLiteral(", ")));
    }
    out().flush();
    return 0;
}

int printBackends()
{
    auto &registry = EngineRegistry::instance();
    for (Engine *e : registry.engines()) {
        const EngineStatus s = e->probe();
        out() << (registry.isAvailable(e->id()) ? "[x] " : "[ ] ") << e->displayName()
              << (s.version.isEmpty() ? QString() : QStringLiteral(" — ") + s.version.section(QLatin1Char('\n'), 0, 0)) << "\n";
        if (!s.programs.isEmpty())
            out() << "      " << s.programs.join(QStringLiteral(", ")) << "\n";
        if (!registry.isAvailable(e->id()) && !s.missingHint.isEmpty())
            out() << "      " << s.missingHint << "\n";
        if (!s.notes.isEmpty())
            out() << "      " << s.notes << "\n";
    }
    out().flush();
    return 0;
}

} // namespace

int runHeadless(const QCommandLineParser &cli)
{
    if (cli.isSet(QStringLiteral("formats")))
        return printFormats();
    if (cli.isSet(QStringLiteral("backends")))
        return printBackends();
    const QStringList files = cli.positionalArguments();
    if (files.isEmpty()) {
        err() << "No archive given." << Qt::endl;
        return 2;
    }
    const QString password = cli.value(QStringLiteral("password"));
    int rc = 0;
    for (const QString &f : files) {
        const QString path = QFileInfo(f).absoluteFilePath();
        rc = qMax(rc, cli.isSet(QStringLiteral("test")) ? testArchive(path, password) : listArchive(path, password));
    }
    return rc;
}
