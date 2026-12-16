#include "export_dxf.hpp"
#include "document.hpp"
#include "group/group.hpp"
#include "entity/entity_line2d.hpp"
#include "entity/entity_arc2d.hpp"
#include "entity/entity_bezier2d.hpp"
#include "entity/entity_circle2d.hpp"
#include "util/paths.hpp"
#include "util/fs_util.hpp"
#include "dxflib/dl_dxf.h"

namespace dune3d {

namespace {

class DxfWrapper {
public:
    DxfWrapper(const std::filesystem::path &path) : m_writer(std::ofstream{path})
    {
        if (m_writer.openFailed())
            throw std::runtime_error("couldn't open file for writing");
    }

    virtual void write_header()
    {
        m_dxf.writeHeader(m_writer);
        m_writer.sectionEnd();

        m_writer.sectionTables();
        write_tables();
        m_writer.sectionEnd();

        m_writer.sectionEntities();
    }

    template <typename Td, typename... Args>
    void write(void (DL_Dxf::*f)(DL_WriterA &, const Td &, const DL_Attributes &), Args &&...args)
    {
        std::invoke(f, m_dxf, m_writer, Td(std::forward<Args>(args)...), DL_Attributes{});
    }
    template <typename Td, typename... Args>
    void write_attrib(void (DL_Dxf::*f)(DL_WriterA &, const Td &, const DL_Attributes &), const DL_Attributes &attrib,
                      Args &&...args)
    {
        std::invoke(f, m_dxf, m_writer, Td(std::forward<Args>(args)...), attrib);
    }
    template <typename Td, typename... Args> void write(void (DL_Dxf::*f)(DL_WriterA &, const Td &), Args &&...args)
    {
        std::invoke(f, m_dxf, m_writer, Td(std::forward<Args>(args)...));
    }

    virtual ~DxfWrapper()
    {
        m_writer.sectionEnd();
        m_dxf.writeObjects(m_writer);
        m_dxf.writeObjectsEnd(m_writer);
        m_writer.dxfEOF();
        m_writer.close();
    }

protected:
    virtual void write_tables()
    {
    }

    DL_Dxf m_dxf;
    DL_WriterA m_writer;
};
} // namespace

void export_dxf_paths(const std::filesystem::path &filename, const Document &doc, const UUID &group_uu)
{
    auto &group = doc.get_group(group_uu);
    if (!group.m_active_wrkpl)
        throw std::runtime_error("needs workplane");

    const auto paths = paths::Paths::from_document(doc, group.m_active_wrkpl, group.m_uuid);
    if (paths.paths.size() == 0)
        return;

    DxfWrapper dxf(filename);
    dxf.write_header();

    for (const auto &path : paths.paths) {
        if (auto rad = dynamic_cast<const IEntityRadius *>(&path.front().second.entity); rad && path.size() == 1) {
            const auto center = path.front().second.transform(rad->get_center());
            dxf.write(&DL_Dxf::writeCircle, center.x, center.y, 0, rad->get_radius());
        }
        else {
            for (auto &[node, edge] : path) {
                const auto p_cur = node.get_pt_for_edge(edge);
                const auto p_next = p_cur == 1 ? 2 : 1;
                if (auto line = dynamic_cast<const EntityLine2D *>(&edge.entity)) {
                    const auto p1 = edge.transform(line->get_point_in_workplane(p_cur));
                    const auto p2 = edge.transform(line->get_point_in_workplane(p_next));

                    dxf.write(&DL_Dxf::writeLine, p1.x, p1.y, 0, p2.x, p2.y, 0);
                }
                else if (auto arc = dynamic_cast<const EntityArc2D *>(&edge.entity)) {
                    const auto center = edge.transform(arc->m_center);
                    const auto v1 = edge.transform(arc->get_point_in_workplane(p_cur)) - center;
                    const auto v2 = edge.transform(arc->get_point_in_workplane(p_next)) - center;
                    const auto a1 = glm::degrees(atan2(v1.y, v1.x));
                    const auto a2 = glm::degrees(atan2(v2.y, v2.x));
                    if (p_cur == 1)
                        dxf.write(&DL_Dxf::writeArc, center.x, center.y, 0, arc->get_radius(), a1, a2);
                    else
                        dxf.write(&DL_Dxf::writeArc, center.x, center.y, 0, arc->get_radius(), a2, a1);
                }
                else if (auto bez = dynamic_cast<const EntityBezier2D *>(&edge.entity)) {
                    const auto p1 = edge.transform(bez->get_point_in_workplane(p_cur));

                    const auto c1 = edge.transform(bez->get_point_in_workplane(p_next == 1 ? 4 : 3));
                    const auto c2 = edge.transform(bez->get_point_in_workplane(p_next == 1 ? 3 : 4));
                    const auto p2 = edge.transform(bez->get_point_in_workplane(p_next));

                    dxf.write(&DL_Dxf::writeSpline, 3, 0, 4, 0, 0);
                    dxf.write(&DL_Dxf::writeControlPoint, p1.x, p1.y, 0, 1);
                    dxf.write(&DL_Dxf::writeControlPoint, c1.x, c1.y, 0, 1);
                    dxf.write(&DL_Dxf::writeControlPoint, c2.x, c2.y, 0, 1);
                    dxf.write(&DL_Dxf::writeControlPoint, p2.x, p2.y, 0, 1);
                }
            }
        }
    }
}

namespace {
class DxfWrapperSketch : public DxfWrapper {
public:
    using DxfWrapper::DxfWrapper;

protected:
    void write_tables() override
    {
        m_writer.tableLayers(2);

        m_dxf.writeLayer(m_writer, DL_LayerData("0", 0), DL_Attributes("", DL_Codes::byblock, 0, "BYLAYER", 1));
        m_dxf.writeLayer(m_writer, DL_LayerData("construction", 0), DL_Attributes("", DL_Codes::blue, 0, "BYLAYER", 1));

        m_writer.tableEnd();
    }
};
} // namespace

void export_dxf_sketch(const std::filesystem::path &filename, const Document &doc, const UUID &group_uu)
{
    auto &group = doc.get_group(group_uu);
    if (!group.m_active_wrkpl)
        throw std::runtime_error("needs workplane");

    DxfWrapperSketch dxf(filename);
    dxf.write_header();

    for (const auto &[uu_en, en] : doc.m_entities) {
        if (en->m_group != group_uu)
            continue;
        auto en_wrkpl = dynamic_cast<const IEntityInWorkplane *>(en.get());
        if (!en_wrkpl)
            continue;
        if (en_wrkpl->get_workplane() != group.m_active_wrkpl)
            continue;

        const char *layer_name = en->m_construction ? "construction" : "0";

        DL_Attributes attrib;
        attrib.setColor(256); // BYLAYER
        attrib.setLayer(layer_name);

        if (auto line = dynamic_cast<const EntityLine2D *>(en.get())) {
            const auto p1 = line->m_p1;
            const auto p2 = line->m_p2;
            dxf.write_attrib(&DL_Dxf::writeLine, attrib, p1.x, p1.y, 0, p2.x, p2.y, 0);
        }
        else if (auto circle = dynamic_cast<const EntityCircle2D *>(en.get())) {
            dxf.write_attrib(&DL_Dxf::writeCircle, attrib, circle->m_center.x, circle->m_center.y, 0,
                             circle->get_radius());
        }
        else if (auto arc = dynamic_cast<const EntityArc2D *>(en.get())) {
            const auto center = arc->m_center;
            const auto v1 = arc->m_from - center;
            const auto v2 = arc->m_to - center;
            const auto a1 = glm::degrees(atan2(v1.y, v1.x));
            const auto a2 = glm::degrees(atan2(v2.y, v2.x));
            dxf.write_attrib(&DL_Dxf::writeArc, attrib, center.x, center.y, 0, arc->get_radius(), a1, a2);
        }
        else if (auto bez = dynamic_cast<const EntityBezier2D *>(en.get())) {
            const auto p1 = bez->m_p1;
            const auto c1 = bez->m_c1;
            const auto c2 = bez->m_c2;
            const auto p2 = bez->m_p2;

            dxf.write_attrib(&DL_Dxf::writeSpline, attrib, 3, 0, 4, 0, 0);
            dxf.write(&DL_Dxf::writeControlPoint, p1.x, p1.y, 0, 1);
            dxf.write(&DL_Dxf::writeControlPoint, c1.x, c1.y, 0, 1);
            dxf.write(&DL_Dxf::writeControlPoint, c2.x, c2.y, 0, 1);
            dxf.write(&DL_Dxf::writeControlPoint, p2.x, p2.y, 0, 1);
        }
    }
}
} // namespace dune3d
