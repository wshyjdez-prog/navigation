#include "mm/fmm/fmm_algorithm.hpp"
#include "io/gps_reader.hpp"
#include "io/mm_writer.hpp"
#include "Wire.h"
#include <QFile>
#include <QFileInfo>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <stdexcept>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {
using namespace p1::algorithms::resident;

bool readAll(QByteArray& data) {
    qsizetype done = 0;
    while (done < data.size()) {
        const auto n = ::read(STDIN_FILENO, data.data() + done, data.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        done += n;
    }
    return true;
}

bool sendFrame(int socket, const QJsonObject& message) {
    const auto data = frame(message);
    qsizetype done = 0;
    while (done < data.size()) {
        const auto n = ::send(socket, data.constData() + done, data.size() - done, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        done += n;
    }
    return !data.isEmpty();
}

bool matchWindow(const QJsonObject& request, FMM::MM::FastMapMatch& model) {
    const auto input = request.value("input").toString();
    const auto output = request.value("output").toString();
    const QFileInfo inputInfo(input);
    if (!inputInfo.isAbsolute() || !inputInfo.isFile() || inputInfo.size() > 32768 ||
        !QFileInfo(output).isAbsolute() || QFileInfo::exists(output)) return false;

    const FMM::MM::FastMapMatchConfig parameters(request.value("k").toInt(),
        request.value("radius").toDouble(), request.value("sigma").toDouble(),
        request.value("reverse").toDouble(-1));
    if (!parameters.validate()) return false;

    FMM::IO::GPSReader reader{FMM::CONFIG::GPSConfig(QFile::encodeName(input).toStdString())};
    if (!reader.has_next_trajectory()) return false;
    const auto trajectory = reader.read_next_trajectory();
    const auto points = trajectory.geom.get_num_points();
    if (points < 2 || points > 256 || reader.has_next_trajectory()) return false;

    FMM::CONFIG::OutputConfig fields;
    fields.write_opath = true;
    fields.write_pgeom = true;
    fields.write_error = true;
    {
        FMM::IO::CSVMatchResultWriter writer(QFile::encodeName(output).toStdString(), fields);
        writer.write_result(trajectory, model.match_traj(trajectory, parameters));
    }
    return QFileInfo(output).isFile();
}

int serve(int wire, char** argv) {
    const auto generation = QString::fromLatin1(argv[3]);
    const FMM::CONFIG::NetworkConfig options{argv[1], "id", "source", "target"};
    if (!options.validate()) return 2;
    FMM::NETWORK::Network network(options); // Native constructor builds the candidate R-tree.
    if (network.get_edge_count() <= 0) return 2;
    FMM::NETWORK::NetworkGraph graph(network);
    auto ubodt = FMM::MM::UBODT::read_ubodt_file(argv[2]);
    if (!ubodt) return 2;
    FMM::MM::FastMapMatch model(network, graph, ubodt);
    if (!sendFrame(wire, {{"v", protocolVersion}, {"kind", "ready"}, {"generation", generation},
                          {"id", "0"}, {"fmm", QLatin1String(revision)}})) return 2;

    qulonglong last = 0;
    while (true) {
        QByteArray header(4, '\0');
        if (!readAll(header)) return 0;
        const auto size = payloadSize(header);
        if (size == 0 || size > maxPayload) return 2;
        QByteArray payload(size, '\0');
        if (!readAll(payload)) return 2;
        const auto request = decode(payload);
        const auto id = request.value("id").toString();
        bool parsed = false;
        const auto seq = id.toULongLong(&parsed);
        if (!parsed || seq <= last || !envelopeMatches(request, generation, id, "match")) return 2;
        last = seq;
        const bool ok = matchWindow(request, model);
        if (!sendFrame(wire, {{"v", protocolVersion}, {"kind", "result"}, {"generation", generation},
                              {"id", id}, {"ok", ok}})) return 2;
    }
}
}

int main(int argc, char** argv) {
    if (argc != 6) return 2;
    bool validParent = false;
    const auto parent = QByteArray(argv[4]).toLongLong(&validParent);
    if (!validParent || ::getppid() != parent) return 2;
    bool validLimit = false;
    const auto bytes = QByteArray(argv[5]).toULongLong(&validLimit);
    rlimit limit{};
    if (!validLimit || bytes == 0 || ::getrlimit(RLIMIT_AS, &limit) != 0) return 2;
    limit.rlim_cur = qMin(limit.rlim_max, static_cast<rlim_t>(qMin(bytes, maxWorkerAddressSpace)));
    limit.rlim_max = limit.rlim_cur;
    if (::setrlimit(RLIMIT_AS, &limit) != 0) return 2;
    const int wire = ::dup(STDOUT_FILENO);
    if (wire < 0 || ::dup2(STDERR_FILENO, STDOUT_FILENO) < 0) return 2;
    // Native FMM diagnostics go to stderr. Only framed replies use the socket.
    try {
        spdlog::set_level(spdlog::level::err);
        return serve(wire, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Resident FMM failed: %s\n", e.what());
        return 2;
    }
}
