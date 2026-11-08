// SPDX-License-Identifier: LGPL-3.0-or-later
// In-process engine on libarchive: reads most formats, writes tar/zip/7z/
// cpio/ar/xar/warc/iso/shar and single-file compressed streams.
#include "engine_factories.h"
#include "libarchive_internal.h"
#include "../process_runner.h"
#include <QFile>
#include <mutex>

namespace qa {
namespace la {

ScopedUtf8Locale::ScopedUtf8Locale()
{
    static const locale_t utf8 = [] {
        for (const char *name : { "C.UTF-8", "C.utf8", "en_US.UTF-8", "en_US.utf8" }) {
            locale_t l = newlocale(LC_CTYPE_MASK, name, nullptr);
            if (l)
                return l;
        }
        return locale_t(nullptr);
    }();
    if (utf8) {
        m_old = uselocale(utf8);
        m_active = true;
    }
}

ScopedUtf8Locale::~ScopedUtf8Locale()
{
    if (m_active)
        uselocale(m_old);
}

QByteArray fsName(const QString &path) { return QFile::encodeName(path); }

QString compressorProgram(const QString &c)
{
    if (c == QLatin1String("brotli")) return findProgram({ QStringLiteral("brotli") });
    if (c == QLatin1String("bzip3")) return findProgram({ QStringLiteral("bzip3") });
    if (c == QLatin1String("lzop")) return findProgram({ QStringLiteral("lzop") });
    if (c == QLatin1String("lrzip")) return findProgram({ QStringLiteral("lrzip") });
    return {};
}

bool compressorUsable(const QString &c)
{
    static const QSet<QString> external { QStringLiteral("brotli"), QStringLiteral("bzip3"),
                                          QStringLiteral("lzop"), QStringLiteral("lrzip") };
    return !external.contains(c) || !compressorProgram(c).isEmpty();
}

FormatInfo formatInfo(const QString &id)
{
    FormatInfo f;
    f.id = id;
    const FormatSpec *spec = FormatRegistry::instance().byId(id);
    if (!spec)
        return f;
    f.compressor = spec->compressor;
    f.compound = spec->tarCompound;
    if (spec->singleFile) { f.kind = Kind::Stream; return f; }
    if (spec->tarCompound) { f.kind = Kind::Tar; return f; }
    static const QHash<QString, Kind> kinds {
        { QStringLiteral("zip"), Kind::Zip }, { QStringLiteral("7z"), Kind::SevenZip },
        { QStringLiteral("rar"), Kind::Rar }, { QStringLiteral("tar"), Kind::Tar },
        { QStringLiteral("cpio"), Kind::Cpio }, { QStringLiteral("ar"), Kind::Ar },
        { QStringLiteral("xar"), Kind::Xar }, { QStringLiteral("warc"), Kind::Warc },
        { QStringLiteral("shar"), Kind::Shar }, { QStringLiteral("iso"), Kind::Iso },
        { QStringLiteral("deb"), Kind::ReadOnly }, { QStringLiteral("rpm"), Kind::ReadOnly },
        { QStringLiteral("cab"), Kind::ReadOnly }, { QStringLiteral("lha"), Kind::ReadOnly },
        { QStringLiteral("uu"), Kind::ReadOnly }, { QStringLiteral("exe"), Kind::ReadOnly },
    };
    f.kind = kinds.value(id, Kind::Unknown);
    return f;
}

Capabilities formatCapabilities(const QString &id)
{
    const FormatInfo f = formatInfo(id);
    if (f.kind == Kind::Unknown || !compressorUsable(f.compressor))
        return Capability::None;
    const Capabilities read = Capability::List | Capability::Extract | Capability::Test;
    const Capabilities rewrite = Capability::Create | Capability::Add | Capability::Delete | Capability::Rename;
    switch (f.kind) {
    case Kind::Zip: return read | rewrite | Capability::Encrypt | Capability::ReadPassword;
    case Kind::SevenZip: case Kind::Tar: case Kind::Cpio: case Kind::Ar:
    case Kind::Xar: case Kind::Warc:
        return read | rewrite;
    case Kind::Stream: return read | Capability::Create;
    case Kind::Iso: return read | Capability::Create;
    case Kind::Shar: return Capability::Create;
    case Kind::Rar: case Kind::ReadOnly: return read;
    case Kind::Unknown: break;
    }
    return Capability::None;
}

} // namespace la

namespace {

class LibArchiveEngine final : public Engine {
public:
    QString id() const override { return QStringLiteral("libarchive"); }
    QString displayName() const override { return QStringLiteral("libarchive"); }

    EngineStatus probe() const override
    {
        static EngineStatus status;
        static std::once_flag once;
        std::call_once(once, [] {
            status.available = true;
            status.version = QString::fromUtf8(archive_version_details());
            for (const char *c : { "brotli", "lzop", "lrzip", "bzip3" }) {
                const QString p = la::compressorProgram(QString::fromLatin1(c));
                if (!p.isEmpty())
                    status.programs << p;
            }
            status.missingHint = QStringLiteral("Install app-arch/libarchive; optional: app-arch/brotli, "
                                                "app-arch/lzop, app-arch/lrzip, app-arch/bzip3");
            status.notes = QStringLiteral("Cannot decrypt 7z or RAR; creates 7z without encryption.");
        });
        return status;
    }

    Capabilities capabilities(const QString &formatId) const override
    {
        return la::formatCapabilities(formatId);
    }

    Result list(const ArchiveRef &a, const QString &pw, OperationContext &ctx, ArchiveListing &out) override
    {
        return la::listArchive(a, pw, ctx, out);
    }
    Result extract(const ExtractRequest &r, OperationContext &ctx) override { return la::extractArchive(r, ctx); }
    Result test(const ArchiveRef &a, const QString &pw, OperationContext &ctx) override
    {
        return la::testArchive(a, pw, ctx);
    }
    Result create(const CreateRequest &r, OperationContext &ctx) override { return la::createArchive(r, ctx); }
    Result update(const UpdateRequest &r, OperationContext &ctx) override { return la::updateArchive(r, ctx); }
};

} // namespace

std::unique_ptr<Engine> createLibArchiveEngine()
{
    return std::make_unique<LibArchiveEngine>();
}

} // namespace qa
