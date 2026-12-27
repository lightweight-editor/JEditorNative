#pragma once

#include "core/HandoffReply.h"
#include "core/SequenceTrial.h"

namespace je {

struct SequencePackage {
    static constexpr int kMaxBytes = 64 * 1024;
    static constexpr int kMaxOrders = 3;
    QString id;
    SourceRef source;
    QString criterion;
    QList<SequencePlan> orders;
};

struct SequenceRead {
    std::optional<SequencePackage> package;
    QString error;
};

struct SequenceLink {
    SourceRef source;
    QString criterion;
    SourceRef attachment;
    int index = -1;
    SequencePlan requested;
    SequencePlan mapped;
    SequencePlan local;

    bool present() const { return index >= 0; }
    bool variant(const SequencePlan& plan) const;
    QString label() const;
};

SourceRef reference(const SequencePackage& package);
QByteArray encodeSequence(const SequencePackage& package);
SequenceRead decodeSequence(const QByteArray& data);
QString sequenceMismatch(const HandoffPackage& source, const SequencePackage& package);
QList<SequencePlan> maskSequences(QList<SequencePlan> orders, const QSet<QString>& disclosed);
bool shareableNode(const QString& node);
std::optional<SequencePlan> mapSequence(SequencePlan order, const QMap<QString, QString>& replacements,
                                       const QSet<QString>& reported);
QString sequenceObservation(const SequenceLink& link, const SequenceTrial& trial, const SequenceTrial* baseline);

}  // namespace je
