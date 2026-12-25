// Helper utilities for discovery: template param collection and validation
#pragma once

#include "parse_core.hpp"
#include "validate.hpp"

#include <cctype>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclTemplate.h>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace gentest::codegen::disc {

inline std::string trim_ascii_copy(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return std::string(text);
}

struct ParsedParenthesizedRow {
    std::vector<std::string> parts;
    bool                     had_empty_item = false;
};

inline ParsedParenthesizedRow parse_parenthesized_row(std::string_view text) {
    const std::string trimmed = trim_ascii_copy(text);
    if (trimmed.size() < 2 || trimmed.front() != '(' || trimmed.back() != ')') {
        return ParsedParenthesizedRow{
            .parts = {trimmed},
        };
    }

    auto split = split_expressions(std::string_view(trimmed).substr(1, trimmed.size() - 2));
    return ParsedParenthesizedRow{
        .parts          = std::move(split.items),
        .had_empty_item = split.had_empty_item,
    };
}

inline bool is_parenthesized_row(std::string_view text) {
    const std::string trimmed = trim_ascii_copy(text);
    return trimmed.size() >= 2 && trimmed.front() == '(' && trimmed.back() == ')';
}

// Whether a class has a constructor for an unprefixed string literal.
inline bool converts_from_string_literal(const clang::CXXRecordDecl *record) {
    if (record == nullptr || !record->hasDefinition()) {
        return false;
    }
    for (const clang::Decl *member : record->getDefinition()->decls()) {
        if (const auto *function_template = llvm::dyn_cast<clang::FunctionTemplateDecl>(member)) {
            member = function_template->getTemplatedDecl();
        }
        const auto *constructor = llvm::dyn_cast<clang::CXXConstructorDecl>(member);
        if (constructor == nullptr || constructor->getNumParams() == 0 || constructor->getMinRequiredArguments() > 1) {
            continue;
        }
        const clang::QualType type = constructor->getParamDecl(0)->getType().getNonReferenceType();
        clang::QualType       element;
        if (const auto *array = llvm::dyn_cast<clang::ArrayType>(type.getCanonicalType())) {
            element = array->getElementType();
        } else if (type->isPointerType()) {
            element = type->getPointeeType();
        }
        if (!element.isNull() && (element->isCharType() || element->isTemplateTypeParmType())) {
            return true;
        }
    }
    return false;
}

inline bool takes_string_literal(const clang::NonTypeTemplateParmDecl &param) {
    if (const auto *record = param.getType()->getAsCXXRecordDecl()) {
        return converts_from_string_literal(record);
    }
    // The arguments of a class template such as FixedString<N> are deduced.
    const auto *deduced = llvm::dyn_cast_or_null<clang::DeducedTemplateSpecializationType>(param.getType()->getContainedDeducedType());
    if (deduced == nullptr) {
        return false;
    }
    const auto *class_template = llvm::dyn_cast_or_null<clang::ClassTemplateDecl>(deduced->getTemplateName().getAsTemplateDecl());
    return class_template != nullptr && converts_from_string_literal(class_template->getTemplatedDecl());
}

// Whether arguments of this type can be class objects, which a string literal
// can initialize in more ways than a constructor of the class itself.
inline bool may_be_class(clang::QualType type) {
    const auto *deduced = type->getContainedDeducedType();
    return deduced != nullptr ? llvm::isa<clang::DeducedTemplateSpecializationType>(deduced)
                              : type->isRecordType() || type->isDependentType();
}

inline auto make_template_param_info(const clang::NamedDecl *param) -> TemplateParamInfo {
    TemplateParamInfo info{};
    info.name = param->getNameAsString();
    if (const auto *ttp = llvm::dyn_cast<clang::TemplateTypeParmDecl>(param)) {
        info.kind    = TemplateParamKind::Type;
        info.is_pack = ttp->isParameterPack();
    } else if (const auto *nttp = llvm::dyn_cast<clang::NonTypeTemplateParmDecl>(param)) {
        info.kind                 = TemplateParamKind::Value;
        info.is_pack              = nttp->isParameterPack();
        info.takes_string_literal = takes_string_literal(*nttp) || (info.is_pack && may_be_class(nttp->getType()));
    } else {
        info.kind    = TemplateParamKind::Template;
        info.is_pack = llvm::cast<clang::TemplateTemplateParmDecl>(param)->isParameterPack();
    }
    info.usage_spelling = info.name;
    if (info.is_pack) {
        info.usage_spelling += "...";
    }
    return info;
}

// Collect function template parameters in declaration order.
// Returns true and fills out on success; returns false if function is not a template.
inline bool collect_template_params(const clang::FunctionDecl &func, std::vector<TemplateParamInfo> &out) {
    const auto *ftd = func.getDescribedFunctionTemplate();
    if (ftd == nullptr) {
        return false;
    }
    const auto *tpl = ftd->getTemplateParameters();
    out.clear();
    out.reserve(tpl->size());
    for (unsigned i = 0; i < tpl->size(); ++i) {
        out.push_back(make_template_param_info(tpl->getParam(i)));
    }
    return true;
}

inline bool validate_template_binding_shape(const TemplateBindingSet &set, const TemplateParamInfo &param,
                                            const std::function<void(const std::string &)> &report) {
    for (const auto &candidate : set.candidates) {
        const bool parenthesized = is_parenthesized_row(candidate);
        if (param.is_pack && !parenthesized) {
            report("template parameter pack '" + param.name + "' requires parenthesized rows in 'template(" + param.name + ", ...)'");
            return false;
        }
        if (!param.is_pack && parenthesized) {
            if (param.kind == TemplateParamKind::Value) {
                continue;
            }
            report("non-pack template parameter '" + param.name + "' does not accept parenthesized rows in 'template(" + param.name +
                   ", ...)'");
            return false;
        }
        if (param.is_pack) {
            const auto parsed = parse_parenthesized_row(candidate);
            if (parsed.had_empty_item) {
                report("template parameter pack '" + param.name + "' does not accept empty row entries in 'template(" + param.name +
                       ", ...)'");
                return false;
            }
        }
    }
    return true;
}

inline std::vector<std::vector<std::string>> build_binding_rows(const TemplateBindingSet &set, const TemplateParamInfo &param) {
    std::vector<std::vector<std::string>> rows;
    rows.reserve(set.candidates.size());
    for (std::size_t i = 0; i < set.candidates.size(); ++i) {
        const auto &candidate = set.candidates[i];
        if (param.is_pack) {
            auto &row = rows.emplace_back(parse_parenthesized_row(candidate).parts);
            // As outside a row, quotes only protect the text in them. A raw string stays one.
            for (auto &part : row) {
                if (!param.takes_string_literal && !part.starts_with('R')) {
                    part = decode_string_literal(part);
                }
            }
        } else if (param.takes_string_literal && i < set.literals.size() && !set.literals[i].empty()) {
            rows.push_back({set.literals[i]});
        } else {
            rows.push_back({trim_ascii_copy(candidate)});
        }
    }
    return rows;
}

inline std::vector<std::vector<std::string>> build_binding_rows_attr_order(const TemplateBindingSet &set) {
    std::vector<std::vector<std::string>> rows;
    rows.reserve(set.candidates.size());
    for (const auto &candidate : set.candidates) {
        if (is_parenthesized_row(candidate)) {
            rows.push_back(parse_parenthesized_row(candidate).parts);
        } else {
            rows.push_back({trim_ascii_copy(candidate)});
        }
    }
    return rows;
}

inline std::vector<std::vector<std::string>> flatten_row_cartesian(const std::vector<std::vector<std::vector<std::string>>> &axes) {
    std::vector<std::vector<std::string>> out;
    if (axes.empty()) {
        out.emplace_back();
        return out;
    }

    out.emplace_back();
    for (const auto &axis : axes) {
        std::vector<std::vector<std::string>> next;
        next.reserve(out.size() * axis.size());
        for (const auto &acc : out) {
            for (const auto &row : axis) {
                auto merged = acc;
                merged.insert(merged.end(), row.begin(), row.end());
                next.push_back(std::move(merged));
            }
        }
        out = std::move(next);
    }

    if (out.empty()) {
        out.emplace_back();
    }
    return out;
}

// Validate that attribute-provided sets cover all declared template parameters by name and shape,
// and that no unknown parameter names are present in attributes.
inline bool validate_template_attributes(const std::vector<TemplateBindingSet>          &template_sets,
                                         const std::vector<TemplateParamInfo>           &decl_order,
                                         const std::function<void(const std::string &)> &report) {
#ifdef GENTEST_DISABLE_TEMPLATE_VALIDATION
    (void)template_sets;
    (void)decl_order;
    (void)report;
    return true;
#else
    std::map<std::string, const TemplateBindingSet *> set_map;
    for (const auto &set : template_sets) {
        set_map.emplace(set.param_name, &set);
    }

    for (const auto &tp : decl_order) {
        const auto it = set_map.find(tp.name);
        if (it == set_map.end()) {
            report("missing 'template(" + tp.name + ", ...)' attribute for template parameter '" + tp.name + "'");
            return false;
        }
        if (!validate_template_binding_shape(*it->second, tp, report)) {
            return false;
        }
    }

    for (const auto &[name, _] : set_map) {
        bool known = false;
        for (const auto &tp : decl_order) {
            if (tp.name == name) {
                known = true;
                break;
            }
        }
        if (!known) {
            report("unknown template parameter '" + name + "' in attributes");
            return false;
        }
    }
    return true;
#endif
}

// Build ordered template argument combinations in declaration order.
inline std::vector<std::vector<std::string>> build_template_arg_combos(const std::vector<TemplateBindingSet> &template_sets,
                                                                       const std::vector<TemplateParamInfo>  &decl_order) {
    std::map<std::string, const TemplateBindingSet *> set_map;
    for (const auto &set : template_sets) {
        set_map.emplace(set.param_name, &set);
    }

    std::vector<std::vector<std::vector<std::string>>> axes;
    axes.reserve(decl_order.size());
    for (const auto &tp : decl_order) {
        axes.push_back(build_binding_rows(*set_map.at(tp.name), tp));
    }
    return flatten_row_cartesian(axes);
}

// Fallback: build combinations by attribute order.
inline std::vector<std::vector<std::string>> build_template_arg_combos_attr_order(const std::vector<TemplateBindingSet> &template_sets) {
    std::vector<std::vector<std::vector<std::string>>> axes;
    axes.reserve(template_sets.size());
    for (const auto &set : template_sets) {
        axes.push_back(build_binding_rows_attr_order(set));
    }
    return flatten_row_cartesian(axes);
}

} // namespace gentest::codegen::disc
